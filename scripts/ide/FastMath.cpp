// Advisory check: a compiler assumption is not evidence of a runtime failure.
#include <clang-tidy/ClangTidyCheck.h>
#include <clang-tidy/ClangTidyModule.h>
#include <clang-tidy/ClangTidyModuleRegistry.h>
#include <clang/AST/ExprCXX.h>

namespace {
using namespace clang;
using namespace clang::ast_matchers;

// Do not classify arbitrary methods or application helpers by spelling alone.
llvm::StringRef classifier(CallExpr const& call) {
    if (auto fn = call.getDirectCallee()) {
        if (!fn->getIdentifier() || isa<CXXMethodDecl>(fn))
            return {};
        auto name = fn->getName();
        if (fn->getBuiltinID() && name.consume_front("__builtin_"))
            return name;
        if (fn->isInStdNamespace() || (fn->isExternC() && fn->getBuiltinID()))
            return name;
        // libc++ re-exports std::__math functions through math.h and cmath.
        auto ns = dyn_cast<NamespaceDecl>(fn->getDeclContext());
        if (ns && ns->isInStdNamespace() && ns->getName() == "__math")
            return name;
    } else if (auto lookup = dyn_cast<UnresolvedLookupExpr>(call.getCallee()->IgnoreParenImpCasts())) {
        // A qualified std::isfinite(T) in an uninstantiated module template
        // has an overload set, not a direct callee. Avoid guessing about ADL.
        if (!lookup->requiresADL() && lookup->getName().isIdentifier() &&
            lookup->decls_begin() != lookup->decls_end()) {
            for (auto decl : lookup->decls())
                if (!decl->isInStdNamespace())
                    return {};
            return lookup->getName().getAsIdentifierInfo()->getName();
        }
    }
    return {};
}

bool infinity(Expr const* expr) {
    expr = expr->IgnoreParenImpCasts();
    if (auto sign = dyn_cast<UnaryOperator>(expr); sign && sign->getOpcode() == UO_Minus)
        expr = sign->getSubExpr()->IgnoreParenImpCasts();
    auto call = dyn_cast<CallExpr>(expr);
    auto fn = call ? call->getDirectCallee() : nullptr;
    if (!fn || !fn->getIdentifier())
        return false;
    if (fn->getBuiltinID()) {
        auto name = fn->getName();
        return name == "__builtin_inf" || name == "__builtin_inff" || name == "__builtin_infl";
    }
    auto method = dyn_cast<CXXMethodDecl>(fn);
    return method && method->getName() == "infinity" && method->getParent()->isInStdNamespace() &&
           method->getParent()->getName() == "numeric_limits";
}

class FastMath final : public tidy::ClangTidyCheck {
public:
    using ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(MatchFinder* finder) override {
        finder->addMatcher(callExpr(isExpansionInMainFile()).bind("call"), this);
        finder->addMatcher(binaryOperator(isExpansionInMainFile(), isComparisonOperator(),
                                          hasLHS(expr(hasType(realFloatingPointType()))))
                               .bind("compare"), this);
    }

    void check(MatchFinder::MatchResult const& match) override {
        auto const& lang = match.Context->getLangOpts();
        if (auto call = match.Nodes.getNodeAs<CallExpr>("call")) {
            auto fp = call->getFPFeaturesInEffect(lang);
            if (!fp.getNoHonorNaNs() && !fp.getNoHonorInfs())
                return;
            auto name = classifier(*call);
            bool nan = name == "isnan" || name == "isunordered";
            bool inf = name == "isinf" || name == "isinf_sign";
            bool both = name == "isfinite" || name == "isnormal" || name == "fpclassify";
            if (!nan && !inf && !both)
                return;
            // The first five __builtin_fpclassify arguments are result codes.
            bool floating = false;
            for (auto arg : call->arguments())
                floating |= arg->isTypeDependent() || arg->getType()->isRealFloatingType();
            if (!floating)
                return;
            report(call->getExprLoc(), name, (nan || both) && fp.getNoHonorNaNs(),
                   (inf || both) && fp.getNoHonorInfs());
        } else if (auto op = match.Nodes.getNodeAs<BinaryOperator>("compare")) {
            auto fp = op->getFPFeaturesInEffect(lang);
            auto left = op->getLHS();
            auto right = op->getRHS();
            if (fp.getNoHonorNaNs() && op->isEqualityOp() &&
                !left->HasSideEffects(*match.Context) && !right->HasSideEffects(*match.Context) &&
                Expr::isSameComparisonOperand(left, right))
                report(op->getOperatorLoc(), "floating self-comparison", true, false);
            else if (fp.getNoHonorInfs() && (infinity(left) || infinity(right)))
                report(op->getOperatorLoc(), "infinity comparison", false, true);
        }
    }

private:
    void report(SourceLocation location, llvm::StringRef operation, bool nan, bool inf) {
        if (nan || inf)
            diag(location, "%0 may be unreliable: the active floating-point mode assumes no %1")
                << operation << (nan && inf ? "NaNs or infinities" : nan ? "NaNs" : "infinities");
    }
};

class MathModule final : public tidy::ClangTidyModule {
    void addCheckFactories(tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<FastMath>("asterbound-fast-math");
    }
};

tidy::ClangTidyModuleRegistry::Add<MathModule> registration("asterbound-math", "Floating point assumptions");
} // namespace
