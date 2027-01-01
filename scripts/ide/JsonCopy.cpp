// Only recommend borrowing for local queries. No fix-it: aliases can invalidate a borrow.
#include <clang-tidy/ClangTidyCheck.h>
#include <clang-tidy/ClangTidyModule.h>
#include <clang-tidy/ClangTidyModuleRegistry.h>

namespace {
using namespace clang;
using namespace clang::ast_matchers;

QualType argument(QualType type, llvm::StringRef name, unsigned index = 0) {
    if (type.isNull())
        return {};
    auto record = dyn_cast_or_null<ClassTemplateSpecializationDecl>(type->getAsCXXRecordDecl());
    if (!record || record->getQualifiedNameAsString() != name || index >= record->getTemplateArgs().size())
        return {};
    auto const& arg = record->getTemplateArgs()[index];
    return arg.getKind() == TemplateArgument::Type ? arg.getAsType() : QualType{};
}

bool named(QualType type, llvm::StringRef name) {
    auto record = type.isNull() ? nullptr : type->getAsCXXRecordDecl();
    return record && record->getQualifiedNameAsString() == name;
}

// Match canonical types even after auto deduction has discarded the aliases.
llvm::StringRef borrow(QualType type) {
    if (named(argument(type, "Star::List"), "Star::Json"))
        return "array_ref()";
    auto map = argument(type, "Star::BasicMap");
    if (named(argument(map, "Star::FlatHashMap"), "Star::String") &&
        named(argument(map, "Star::FlatHashMap", 1), "Star::Json"))
        return "object_ref()";
    return {};
}

VarDecl const* variable(Expr const* expr) {
    auto ref = dyn_cast_or_null<DeclRefExpr>(expr->IgnoreParenImpCasts());
    return ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
}

struct Queries {
    VarDecl const& copy;
    VarDecl const& owner;
    bool read = false;

    // Reject other uses of either variable, including moves, captures, writes
    // and escapes. An intervening opaque call may need the original snapshot.
    bool inspect(Stmt const* stmt) {
        if (!stmt)
            return true;
        if (auto ref = dyn_cast<DeclRefExpr>(stmt))
            return ref->getDecl() != &copy && ref->getDecl() != &owner;
        if (auto call = dyn_cast<CXXMemberCallExpr>(stmt)) {
            auto method = call->getMethodDecl();
            if (!method || !method->isConst() || call->getNumArgs() != 0)
                return false;
            auto object = call->getImplicitObjectArgument()->IgnoreParenImpCasts();
            if (auto arrow = dyn_cast<CXXOperatorCallExpr>(object);
                arrow && arrow->getOperator() == OO_Arrow)
                object = arrow->getArg(0);
            if (variable(object) != &copy)
                return false;
            if (isa<CXXConversionDecl>(method))
                return call->getType()->isBooleanType();
            if (!method->getIdentifier())
                return false;
            auto name = method->getName();
            if (name == "has_value")
                return true;
            if (name != "size" && name != "empty" && name != "is_null" && name != "type")
                return false;
            read = true;
            return true;
        }
        if (isa<CallExpr, LambdaExpr, CXXConstructExpr, CoroutineSuspendExpr>(stmt))
            return false;
        for (auto child : stmt->children())
            if (!inspect(child))
                return false;
        return true;
    }
};

class JsonCopy final : public tidy::ClangTidyCheck {
public:
    using ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(MatchFinder* finder) override {
        finder->addMatcher(declStmt(isExpansionInMainFile(), hasSingleDecl(varDecl(hasLocalStorage(),
            hasType(qualType(hasCanonicalType(recordType()))), hasInitializer(expr())).bind("copy")),
            hasParent(compoundStmt().bind("block"))).bind("decl"), this);
        finder->addMatcher(cxxForRangeStmt(isExpansionInMainFile()).bind("loop"), this);
    }

    void check(MatchFinder::MatchResult const& match) override {
        auto const& nodes = match.Nodes;
        if (auto loop = nodes.getNodeAs<CXXForRangeStmt>("loop")) {
            auto copy = loop->getLoopVariable();
            auto owner = variable(loop->getRangeInit());
            if (!owner || !copy || !named(copy->getType(), "Star::Json") ||
                borrow(owner->getType().getNonReferenceType()) != "array_ref()")
                return;
            Queries uses{*copy, *owner};
            if (uses.inspect(loop->getBody()) && uses.read)
                diag(copy->getLocation(), "read-only Json loop copies a shared value; consider const& if the array stays stable");
            return;
        }
        auto copy = nodes.getNodeAs<VarDecl>("copy");
        auto init = copy->getInit()->IgnoreUnlessSpelledInSource();
        if (auto ctor = dyn_cast<CXXConstructExpr>(init); ctor && ctor->getConstructor()->isCopyConstructor())
            init = ctor->getArg(0)->IgnoreParenImpCasts();
        auto owner = variable(init);
        llvm::StringRef accessor;
        if (auto call = dyn_cast<CXXMemberCallExpr>(init)) {
            auto fn = call->getMethodDecl();
            if (!fn || !fn->getIdentifier() || fn->getName() != "as" ||
                fn->getParent()->getQualifiedNameAsString() != "Star::Json")
                return;
            auto args = fn->getTemplateSpecializationArgs();
            if (!args || !args->size() || args->get(0).getKind() != TemplateArgument::Type)
                return;
            accessor = borrow(args->get(0).getAsType());
            if (accessor.empty())
                return;
            owner = variable(call->getImplicitObjectArgument());
        } else if (!owner || !match.Context->hasSameUnqualifiedType(
                       owner->getType().getNonReferenceType(), copy->getType()) || borrow(copy->getType()).empty())
            return;
        if (!owner || !owner->hasLocalStorage() || !owner->getType().getNonReferenceType().isConstQualified())
            return;
        auto body = nodes.getNodeAs<CompoundStmt>("block");
        auto decl = nodes.getNodeAs<DeclStmt>("decl");
        Queries uses{*copy, *owner};
        for (auto it = std::find(body->body_begin(), body->body_end(), decl) + 1; it != body->body_end(); ++it)
            if (!uses.inspect(*it))
                return;
        if (uses.read)
            diag(copy->getLocation(), "read-only JSON container copy; consider %0 if the owner stays stable")
                << (accessor.empty() ? llvm::StringRef("const&") : accessor);
    }
};

class JsonModule final : public tidy::ClangTidyModule {
    void addCheckFactories(tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<JsonCopy>("asterbound-json-copy");
    }
};
tidy::ClangTidyModuleRegistry::Add<JsonModule> registration("asterbound-json", "JSON copies");
} // namespace
