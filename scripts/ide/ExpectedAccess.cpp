// Loaded by the pinned clang-tidy, not linked into the game.
#include <clang-tidy/ClangTidyCheck.h>
#include <clang-tidy/ClangTidyModule.h>
#include <clang-tidy/ClangTidyModuleRegistry.h>
#include <clang/Analysis/CFG.h>
#include <deque>
#include <map>
#include <optional>

namespace {
using namespace clang;
using namespace clang::ast_matchers;

// Absence means unknown. Keep a fact only if all reachable predecessors agree.
enum class Arm { Value, Error };
using Facts = std::map<VarDecl const*, Arm>;

bool standard(DeclContext const* context, llvm::StringRef name) {
    auto record = dyn_cast_or_null<ClassTemplateSpecializationDecl>(context);
    return record && record->isInStdNamespace() && record->getName() == name;
}

Expr const* unwrap(Expr const* expr) {
    while (expr) {
        expr = expr->IgnoreParenImpCasts();
        if (auto temp = dyn_cast<MaterializeTemporaryExpr>(expr))
            expr = temp->getSubExpr();
        else if (auto bound = dyn_cast<CXXBindTemporaryExpr>(expr))
            expr = bound->getSubExpr();
        else if (auto clean = dyn_cast<ExprWithCleanups>(expr))
            expr = clean->getSubExpr();
        else if (auto call = dyn_cast<CallExpr>(expr); call && call->isCallToStdMove())
            expr = call->getArg(0);
        else
            break;
    }
    return expr;
}

VarDecl const* variable(Expr const* expr) {
    auto ref = dyn_cast_or_null<DeclRefExpr>(unwrap(expr));
    return ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
}

Expr const* receiver(CallExpr const& call) {
    if (auto member = dyn_cast<CXXMemberCallExpr>(&call))
        return member->getImplicitObjectArgument();
    if (isa<CXXOperatorCallExpr>(call) && call.getNumArgs())
        return call.getArg(0);
    return nullptr;
}

std::optional<Arm> known(Expr const* expr, Facts const& facts) {
    if (auto it = facts.find(variable(expr)); it != facts.end())
        return it->second;
    auto ctor = dyn_cast_or_null<CXXConstructExpr>(unwrap(expr));
    if (!ctor || !standard(ctor->getConstructor()->getParent(), "expected"))
        return {};
    if (!ctor->getNumArgs())
        return Arm::Value;
    auto first = ctor->getArg(0);
    auto type = first->getType()->getAsCXXRecordDecl();
    if (standard(type, "expected"))
        return known(first, facts);
    if (standard(type, "unexpected") ||
        (type && type->isInStdNamespace() && type->getName() == "unexpect_t"))
        return Arm::Error;
    return Arm::Value;
}

struct Guard {
    VarDecl const* object = nullptr;
    bool positive = true;
};

Guard guard(Expr const* expr) {
    expr = unwrap(expr);
    if (auto unary = dyn_cast_or_null<UnaryOperator>(expr);
        unary && unary->getOpcode() == UO_LNot) {
        auto result = guard(unary->getSubExpr());
        result.positive = !result.positive;
        return result;
    }
    if (auto call = dyn_cast_or_null<CXXMemberCallExpr>(expr)) {
        auto method = call->getMethodDecl();
        if (method && standard(method->getParent(), "expected") &&
            (isa<CXXConversionDecl>(method) ||
             method->getIdentifier() && method->getName() == "has_value"))
            return {variable(receiver(*call)), true};
    }
    return {};
}

class ExpectedAccess final : public tidy::ClangTidyCheck {
public:
    using ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(MatchFinder* finder) override {
        finder->addMatcher(functionDecl(isExpansionInMainFile(), isDefinition(),
                                        hasBody(stmt(hasDescendant(callExpr(callee(
                                            cxxMethodDecl(ofClass(classTemplateSpecializationDecl(
                                                hasName("expected"))))))))))
                               .bind("fn"),
                           this);
    }

    void check(MatchFinder::MatchResult const& result) override {
        auto fn = result.Nodes.getNodeAs<FunctionDecl>("fn");
        CFG::BuildOptions options;
        options.setAllAlwaysAdd();
        auto graph = CFG::buildCFG(fn, const_cast<Stmt*>(fn->getBody()), result.Context, options);
        if (!graph)
            return;
        std::vector<std::optional<Facts>> inputs(graph->getNumBlockIDs());
        std::deque<CFGBlock const*> queue{&graph->getEntry()};
        inputs[queue.front()->getBlockID()].emplace();
        while (!queue.empty()) {
            auto block = queue.front();
            queue.pop_front();
            auto facts = *inputs[block->getBlockID()];
            transfer(*block, facts, false);
            auto test = block->succ_size() == 2 ? guard(block->getLastCondition()) : Guard{};
            unsigned index = 0;
            for (CFGBlock const* next : block->succs()) {
                bool truth = index++ == 0;
                if (!next)
                    continue;
                if (test.object)
                    facts[test.object] = truth == test.positive ? Arm::Value : Arm::Error;
                auto& input = inputs[next->getBlockID()];
                if (!input) {
                    input = facts;
                    queue.push_back(next);
                } else if (std::erase_if(*input, [&](auto const& entry) {
                               auto it = facts.find(entry.first);
                               return it == facts.end() || it->second != entry.second;
                           })) {
                    queue.push_back(next);
                }
            }
        }
        // Emit only after loop back-edges and early exits have converged.
        for (auto block : *graph)
            if (auto& input = inputs[block->getBlockID()])
                transfer(*block, *input, true);
    }
private:
    void transfer(CFGBlock const& block, Facts& facts, bool emit) {
        for (auto element : block) {
            auto node = element.getAs<CFGStmt>();
            if (!node)
                continue;
            auto stmt = node->getStmt();
            if (auto decl = dyn_cast<DeclStmt>(stmt); decl && decl->isSingleDecl()) {
                auto var = dyn_cast<VarDecl>(decl->getSingleDecl());
                if (var && standard(var->getType()->getAsCXXRecordDecl(), "expected")) {
                    facts.erase(var);
                    if (auto arm = known(var->getInit(), facts))
                        facts[var] = *arm;
                }
            }
            auto call = dyn_cast<CallExpr>(stmt);
            if (!call || call->isCallToStdMove())
                continue;
            auto callee = call->getDirectCallee();
            auto method = dyn_cast_or_null<CXXMethodDecl>(callee);
            if (method && standard(method->getParent(), "expected")) {
                auto object = receiver(*call);
                auto op = method->getOverloadedOperator();
                auto name = method->getIdentifier() ? method->getName() : llvm::StringRef{};
                if (op == OO_Equal || name == "swap" || name == "emplace") {
                    if (auto var = variable(object)) {
                        facts.erase(var);
                        if (name == "emplace")
                            facts[var] = Arm::Value;
                    }
                    if (name == "swap")
                        facts.erase(variable(call->getArg(0)));
                } else if (emit && (name == "error" || name == "value" || op == OO_Star ||
                                    op == OO_Arrow)) {
                    auto arm = name == "error" ? Arm::Error : Arm::Value;
                    if (known(object, facts) != arm)
                        diag(call->getExprLoc(),
                             "std::expected %0 access without a proven %0 state")
                            << (arm == Arm::Value ? "value" : "error");
                }
                continue;
            }
            for (unsigned i = 0; i < call->getNumArgs(); ++i) {
                auto arg = call->getArg(i);
                if (auto address = dyn_cast<UnaryOperator>(arg->IgnoreParenImpCasts());
                    address && address->getOpcode() == UO_AddrOf)
                    arg = address->getSubExpr();
                if (callee && i < callee->getNumParams()) {
                    auto param = callee->getParamDecl(i)->getType();
                    if (param->isReferenceType() && param.getNonReferenceType().isConstQualified())
                        continue;
                }
                facts.erase(variable(arg));
            }
        }
    }
};

class ProjectModule final : public tidy::ClangTidyModule {
    void addCheckFactories(tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<ExpectedAccess>("asterbound-unchecked-expected");
    }
};

tidy::ClangTidyModuleRegistry::Add<ProjectModule> registration("asterbound", "Asterbound checks");
}  // namespace
