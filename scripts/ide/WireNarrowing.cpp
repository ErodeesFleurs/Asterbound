// Check the conversion at the DataStream boundary, including casts hidden by its templates.
#include <clang-tidy/ClangTidyCheck.h>
#include <clang-tidy/ClangTidyModule.h>
#include <clang-tidy/ClangTidyModuleRegistry.h>
#include <clang/AST/ParentMapContext.h>

namespace {
using namespace clang;
using namespace clang::ast_matchers;

QualType firstType(FunctionDecl const& fn) {
    auto args = fn.getTemplateSpecializationArgs();
    if (!args || !args->size() || args->get(0).getKind() != TemplateArgument::Type)
        return {};
    return args->get(0).getAsType();
}

bool sameValue(Expr const* a, Expr const* b) {
    a = a->IgnoreParenImpCasts();
    b = b->IgnoreParenImpCasts();
    if (auto size = dyn_cast<CXXMemberCallExpr>(a)) {
        auto other = dyn_cast<CXXMemberCallExpr>(b);
        auto fn = size->getMethodDecl();
        if (!other || !fn || fn != other->getMethodDecl() || !fn->getIdentifier() || fn->getName() != "size" ||
            !fn->isConst() || size->getNumArgs() || other->getNumArgs())
            return false;
        a = size->getImplicitObjectArgument();
        b = other->getImplicitObjectArgument();
    }
    return Expr::isSameComparisonOperand(a, b);
}

bool proves(Expr const* condition, bool positive, Expr const* value, QualType target, ASTContext& ctx) {
    condition = condition->IgnoreParenImpCasts();
    if (auto op = dyn_cast<UnaryOperator>(condition); op && op->getOpcode() == UO_LNot)
        return proves(op->getSubExpr(), !positive, value, target, ctx);
    if (auto call = dyn_cast<CallExpr>(condition); positive && call && call->getNumArgs() == 1) {
        auto fn = call->getDirectCallee();
        auto type = fn ? firstType(*fn) : QualType{};
        return !type.isNull() && fn->isInStdNamespace() && fn->getIdentifier() && fn->getName() == "in_range" &&
               ctx.hasSameUnqualifiedType(type, target) && sameValue(call->getArg(0), value);
    }
    auto cmp = dyn_cast<BinaryOperator>(condition);
    if (!cmp || !cmp->isComparisonOp() || !sameValue(cmp->getLHS(), value) ||
        !value->getType()->isUnsignedIntegerType() || !cmp->getRHS()->getType()->isIntegerType() ||
        cmp->getRHS()->isValueDependent())
        return false;
    auto op = positive ? cmp->getOpcode() : BinaryOperator::negateComparisonOp(cmp->getOpcode());
    if (op != BO_LE && op != BO_LT)
        return false;
    auto limit = cmp->getRHS()->getIntegerConstantExpr(ctx);
    if (!limit || limit->isNegative())
        return false;
    if (op == BO_LT && !limit->isZero())
        --*limit;
    return limit->getActiveBits() <= ctx.getIntWidth(target) - target->isSignedIntegerType();
}

bool guarded(CallExpr const& call, Expr const* value, QualType target, ASTContext& ctx) {
    Stmt const* child = &call;
    while (true) {
        auto parents = ctx.getParents(*child);
        if (parents.size() != 1)
            return false;
        if (auto var = parents[0].get<VarDecl>()) {
            parents = ctx.getParents(*var);
            if (parents.size() != 1)
                return false;
        }
        auto parent = parents[0].get<Stmt>();
        if (!parent || isa<LambdaExpr>(parent))
            return false;
        if (auto branch = dyn_cast<IfStmt>(parent); branch && branch->getThen() == child && !branch->isConstexpr())
            return proves(branch->getCond(), true, value, target, ctx);
        if (auto block = dyn_cast<CompoundStmt>(parent)) {
            auto it = std::find(block->body_begin(), block->body_end(), child);
            if (it == block->body_begin()) {
                child = block;
                continue;
            }
            if (it == block->body_end())
                return false;
            // Packet writers can emit an independent header between the count
            // check and the count itself. Only step over a direct field write
            // with an error return, never a mutation or arbitrary helper.
            auto guard = dyn_cast<IfStmt>(*--it);
            while (guard && guard->getInit() && !guard->getElse() && isa<ReturnStmt>(guard->getThen()) &&
                   it != block->body_begin()) {
                auto decl = dyn_cast<DeclStmt>(guard->getInit());
                auto var = decl && decl->isSingleDecl() ? dyn_cast<VarDecl>(decl->getSingleDecl()) : nullptr;
                auto write = var && var->hasInit() ? dyn_cast<CXXMemberCallExpr>(
                    var->getInit()->IgnoreUnlessSpelledInSource()) : nullptr;
                auto fn = write ? write->getMethodDecl() : nullptr;
                if (!fn || !fn->getIdentifier() || fn->getName() != "write" ||
                    fn->getParent()->getQualifiedNameAsString() != "Star::DataStream" ||
                    write->getNumArgs() != 1 || write->getArg(0)->HasSideEffects(ctx))
                    return false;
                guard = dyn_cast<IfStmt>(*--it);
            }
            if (!guard || guard->getInit() || guard->getElse() || guard->isConstexpr())
                return false;
            auto exit = guard->getThen();
            if (auto body = dyn_cast<CompoundStmt>(exit); body && body->size() == 1)
                exit = body->body_front();
            return isa<ReturnStmt, CXXThrowExpr>(exit) && proves(guard->getCond(), false, value, target, ctx);
        }
        child = parent;
    }
}

bool loses(QualType from, QualType to, ASTContext& ctx) {
    if (from.isNull() || to.isNull() || !to->isIntegerType() || to->isBooleanType() || from->isBooleanType())
        return false;
    if (from->isRealFloatingType())
        return true;
    if (!from->isIntegerType())
        return false;
    return (from->isSignedIntegerType() && to->isUnsignedIntegerType()) ||
           ctx.getIntWidth(from) - from->isSignedIntegerType() > ctx.getIntWidth(to) - to->isSignedIntegerType();
}

class WireNarrowing final : public tidy::ClangTidyCheck {
public:
    using ClangTidyCheck::ClangTidyCheck;
    void registerMatchers(MatchFinder* finder) override {
        finder->addMatcher(callExpr(isExpansionInMainFile(), callee(cxxMethodDecl(
            ofClass(cxxRecordDecl(hasName("::Star::DataStream")))))).bind("call"), this);
    }

    void check(MatchFinder::MatchResult const& match) override {
        auto call = match.Nodes.getNodeAs<CallExpr>("call");
        auto method = dyn_cast_or_null<CXXMethodDecl>(call->getDirectCallee());
        if (!method || method->getNumParams() != 1 || !call->getNumArgs() || call->isTypeDependent())
            return;
        auto& ctx = *match.Context;
        auto arg = call->getArg(call->getNumArgs() - 1);
        auto name = method->getIdentifier() ? method->getName() : llvm::StringRef{};
        auto parameter = method->getParamDecl(0)->getType().getNonReferenceType().getUnqualifiedType();
        QualType wire;
        if (name == "cread" || name == "cwrite")
            wire = firstType(*method);
        else if (name == "vuread" || name == "vuwrite")
            wire = ctx.getIntTypeForBitwidth(64, false);
        else if (name == "viread" || name == "viwrite")
            wire = ctx.getIntTypeForBitwidth(64, true);
        else if (name == "vsread" || name == "vswrite")
            wire = ctx.getSizeType();
        else if (name == "write" || name == "write_vlq_u" || name == "write_vlq_i" || name == "write_vlq_s" ||
                 method->getOverloadedOperator() == OO_LessLess)
            wire = parameter;
        else
            return;
        if (name.ends_with("read")) {
            if (loses(wire, parameter, ctx))
                diag(arg->getExprLoc(), "wire read from %0 to %1 may lose range; validate before conversion") << wire << parameter;
            return;
        }
        if (wire.isNull() || !wire->isIntegerType())
            return;
        auto value = arg->IgnoreParens();
        if (auto temp = dyn_cast<MaterializeTemporaryExpr>(value->IgnoreImpCasts()))
            value = temp->getSubExpr()->IgnoreParens();
        auto target = loses(parameter, wire, ctx) ? wire : parameter;
        while (auto cast = dyn_cast<CastExpr>(value)) {
            if (loses(cast->getSubExpr()->getType(), cast->getType(), ctx))
                target = cast->getType();
            value = cast->getSubExpr()->IgnoreParens();
        }
        if (!loses(value->getType(), target, ctx) || value->isValueDependent())
            return;
        if (value->getType()->isIntegerType()) {
            if (auto number = value->getIntegerConstantExpr(ctx)) {
                auto width = ctx.getIntWidth(target);
                if (number->isNegative() ? target->isSignedIntegerType() && number->isSignedIntN(width)
                                         : number->getActiveBits() <= width - target->isSignedIntegerType())
                    return;
            }
            if (guarded(*call, value, target, ctx))
                return;
        }
        diag(value->getExprLoc(), "wire write from %0 to %1 may lose range; validate before conversion")
            << value->getType() << target;
    }
};
class WireModule final : public tidy::ClangTidyModule {
    void addCheckFactories(tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<WireNarrowing>("asterbound-wire-narrowing");
    }
};
tidy::ClangTidyModuleRegistry::Add<WireModule> registration("asterbound-wire", "Wire conversions");
} // namespace
