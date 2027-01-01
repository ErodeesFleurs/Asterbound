// Advisory, intraprocedural check for non-owning container handles across callbacks.
#include <clang-tidy/ClangTidyCheck.h>
#include <clang-tidy/ClangTidyModule.h>
#include <clang-tidy/ClangTidyModuleRegistry.h>
#include <clang/Analysis/CFG.h>
#include <deque>
#include <map>
#include <optional>
#include <set>

namespace {
using namespace clang;
using namespace clang::ast_matchers;

Expr const* strip(Expr const* expr) {
    while (expr) {
        expr = expr->IgnoreParenImpCasts();
        if (auto clean = dyn_cast<ExprWithCleanups>(expr))
            expr = clean->getSubExpr();
        else if (auto temp = dyn_cast<MaterializeTemporaryExpr>(expr))
            expr = temp->getSubExpr();
        else if (auto bound = dyn_cast<CXXBindTemporaryExpr>(expr))
            expr = bound->getSubExpr();
        else if (auto ctor = dyn_cast<CXXConstructExpr>(expr); ctor && ctor->getNumArgs() == 1)
            expr = ctor->getArg(0);
        else
            break;
    }
    return expr;
}

bool wrapper(QualType type) {
    auto record = dyn_cast_or_null<ClassTemplateSpecializationDecl>(type->getAsCXXRecordDecl());
    if (!record || !record->isInStdNamespace())
        return false;
    auto name = record->getName();
    if (name == "reference_wrapper" || name == "span" || name == "basic_string_view")
        return true;
    if (name != "expected" && name != "optional")
        return false;
    auto const& first = record->getTemplateArgs()[0];
    return first.getKind() == TemplateArgument::Type && wrapper(first.getAsType());
}

bool borrowed(VarDecl const& var, Expr const* init) {
    if (!init || !var.hasLocalStorage() || var.isImplicit())
        return false;
    auto type = var.getType();
    if (wrapper(type.getNonReferenceType()))
        return true;
    auto expr = strip(init);
    if (auto address = dyn_cast<UnaryOperator>(expr); address && address->getOpcode() == UO_AddrOf)
        expr = strip(address->getSubExpr());
    if (auto member = dyn_cast<MemberExpr>(expr); member && type->isReferenceType())
        return true;
    if (isa<ArraySubscriptExpr>(expr))
        return type->isReferenceType() || type->isPointerType();
    auto call = dyn_cast<CallExpr>(expr);
    if (!call)
        return false;
    auto fn = call->getDirectCallee();
    if (!fn)
        return false;
    auto name = fn->getIdentifier() ? fn->getName() : llvm::StringRef{};
    auto op = fn->getOverloadedOperator();
    if (type->isReferenceType() || type->isPointerType())
        return op == OO_Subscript || op == OO_Star || name == "get" || name == "at" ||
               name == "front" || name == "back" || name == "data" || name == "value" ||
               name == "find" || name == "begin";
    // A lookup returning an owning object or a string offset is not an iterator.
    auto method = dyn_cast<CXXMethodDecl>(fn);
    if (!method || !type->isRecordType())
        return false;
    auto owner = method->getParent();
    if (!owner->lookup(&owner->getASTContext().Idents.get("end")).empty())
        return name == "find" || name == "begin" || name == "cbegin" || name == "lower_bound" ||
               name == "upper_bound";
    return false;
}

bool boundary(CallExpr const& call);

// A local lambda used as a helper is not itself an external dispatch. Inspect
// its body for forwarding, but don't recurse into arbitrary callees.
bool forwards(Stmt const& stmt) {
    if (isa<LambdaExpr>(stmt))
        return false;
    if (auto call = dyn_cast<CallExpr>(&stmt); call && boundary(*call))
        return true;
    for (auto child : stmt.children())
        if (child && forwards(*child))
            return true;
    return false;
}

bool boundary(CallExpr const& call) {
    auto fn = call.getDirectCallee();
    if (!fn)
        return call.getCallee()->getType()->isFunctionPointerType();
    if (fn->getOverloadedOperator() == OO_Call) {
        auto method = dyn_cast<CXXMethodDecl>(fn);
        auto op = dyn_cast<CXXOperatorCallExpr>(&call);
        if (method && method->getParent()->isLambda() && op && op->getNumArgs()) {
            auto ref = dyn_cast<DeclRefExpr>(strip(op->getArg(0)));
            auto var = ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
            if (var && var->isLocalVarDecl() && var->hasInit() &&
                isa<LambdaExpr>(strip(var->getInit())) && method->hasBody())
                return forwards(*method->getBody());
        }
        return true;
    }
    if (!fn->getIdentifier())
        return false;
    auto name = fn->getName();
    return name == "invoke" || name == "invoke_r" || name == "call_function" ||
           name == "dispatch" || name == "emit" || name == "run_callback";
}

struct Path {
    SourceLocation origin;
    SourceLocation callback;
};
// At a join retain a crossed path in preference to an uncrossed one. Absence
// means there is no live borrow, not that the variable is safe on every path.
using State = std::map<VarDecl const*, Path>;

struct Assignment {
    DeclRefExpr const* lhs = nullptr;
    Expr const* rhs = nullptr;
};

Assignment assignment(Stmt const* stmt) {
    if (auto op = dyn_cast<BinaryOperator>(stmt); op && op->getOpcode() == BO_Assign)
        return {dyn_cast<DeclRefExpr>(strip(op->getLHS())), op->getRHS()};
    if (auto op = dyn_cast<CXXOperatorCallExpr>(stmt); op && op->getOperator() == OO_Equal)
        return {dyn_cast<DeclRefExpr>(strip(op->getArg(0))), op->getArg(1)};
    return {};
}

class ReentrantBorrow final : public tidy::ClangTidyCheck {
public:
    using ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(MatchFinder* finder) override {
        finder->addMatcher(functionDecl(isExpansionInMainFile(), isDefinition(),
            hasBody(stmt(hasDescendant(varDecl(hasLocalStorage())), hasDescendant(callExpr()))))
            .bind("fn"), this);
    }

    void check(MatchFinder::MatchResult const& match) override {
        auto fn = match.Nodes.getNodeAs<FunctionDecl>("fn");
        CFG::BuildOptions options;
        options.setAllAlwaysAdd();
        auto cfg = CFG::buildCFG(fn, fn->getBody(), match.Context, options);
        if (!cfg)
            return;
        std::set<DeclRefExpr const*> writes;
        for (auto block : *cfg)
            for (auto element : *block)
                if (auto node = element.getAs<CFGStmt>()) {
                    auto lhs = assignment(node->getStmt()).lhs;
                    if (lhs && !lhs->getDecl()->getType()->isReferenceType())
                        writes.insert(lhs);
                }
        std::vector<std::optional<State>> inputs(cfg->getNumBlockIDs());
        std::deque<CFGBlock const*> queue{&cfg->getEntry()};
        inputs[queue.front()->getBlockID()].emplace();
        while (!queue.empty()) {
            auto block = queue.front();
            queue.pop_front();
            auto state = *inputs[block->getBlockID()];
            for (auto element : *block) {
                auto node = element.getAs<CFGStmt>();
                if (!node)
                    continue;
                auto stmt = node->getStmt();
                if (auto decl = dyn_cast<DeclStmt>(stmt); decl && decl->isSingleDecl()) {
                    if (auto var = dyn_cast<VarDecl>(decl->getSingleDecl())) {
                        state.erase(var);
                        if (borrowed(*var, var->getInit()))
                            state[var] = {var->getLocation(), {}};
                    }
                }
                auto [lhs, rhs] = assignment(stmt);
                if (lhs && writes.contains(lhs)) {
                    if (auto var = dyn_cast<VarDecl>(lhs->getDecl())) {
                        state.erase(var);
                        if (borrowed(*var, rhs))
                            state[var] = {lhs->getLocation(), {}};
                    }
                }
                if (auto call = dyn_cast<CallExpr>(stmt); call && boundary(*call)) {
                    for (auto& [var, path] : state)
                        if (path.callback.isInvalid())
                            path.callback = call->getExprLoc();
                }
                auto ref = dyn_cast<DeclRefExpr>(stmt);
                if (!ref || writes.contains(ref))
                    continue;
                auto it = state.find(dyn_cast<VarDecl>(ref->getDecl()));
                if (it == state.end() || it->second.callback.isInvalid())
                    continue;
                diag(ref->getLocation(), "borrow %0 reused after a potentially reentrant callback; reacquire it or retain ownership") << it->first;
                diag(it->second.origin, "borrow acquired here", DiagnosticIDs::Note);
                diag(it->second.callback, "callback may invalidate this borrow", DiagnosticIDs::Note);
                state.erase(it);
            }
            for (CFGBlock const* next : block->succs()) {
                if (!next)
                    continue;
                auto& input = inputs[next->getBlockID()];
                bool changed = !input;
                if (!input)
                    input.emplace();
                for (auto [var, path] : state) {
                    auto [it, inserted] = input->try_emplace(var, path);
                    changed |= inserted;
                    if (it->second.callback.isInvalid() && path.callback.isValid()) {
                        it->second = path;
                        changed = true;
                    }
                }
                if (changed)
                    queue.push_back(next);
            }
        }
    }
};

class BorrowModule final : public tidy::ClangTidyModule {
    void addCheckFactories(tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<ReentrantBorrow>("asterbound-reentrant-borrow");
    }
};

tidy::ClangTidyModuleRegistry::Add<BorrowModule> registration("asterbound-borrow", "Borrow checks");
} // namespace
