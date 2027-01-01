// Advisory clang-tidy check. Track outstanding submissions, not just lambda syntax.
#include <clang-tidy/ClangTidyCheck.h>
#include <clang-tidy/ClangTidyModule.h>
#include <clang-tidy/ClangTidyModuleRegistry.h>
#include <clang/Analysis/CFG.h>
#include <deque>
#include <map>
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
        else if (auto call = dyn_cast<CallExpr>(expr); call && call->isCallToStdMove())
            expr = call->getArg(0);
        else
            break;
    }
    return expr;
}

VarDecl const* variable(Expr const* expr) {
    auto ref = dyn_cast_or_null<DeclRefExpr>(strip(expr));
    return ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
}

LambdaExpr const* closure(Expr const* expr) {
    while ((expr = strip(expr))) {
        if (auto lambda = dyn_cast<LambdaExpr>(expr))
            return lambda;
        if (auto ctor = dyn_cast<CXXConstructExpr>(expr); ctor && ctor->getNumArgs() == 1) {
            auto type = ctor->getConstructor()->getParent();
            if (!type->isLambda() && type->getName() != "function" && type->getName() != "UniqueFunction" &&
                type->getName() != "move_only_function")
                break;
            expr = ctor->getArg(0);
        } else if (auto var = variable(expr); var && var->hasLocalStorage() && var->hasInit() &&
                   var->getType()->getAsCXXRecordDecl() &&
                   var->getType()->getAsCXXRecordDecl()->isLambda()) {
            expr = var->getInit();
        } else {
            break;
        }
    }
    return nullptr;
}

// A copied view or reference_wrapper is still a borrow. A copied reference
// variable, in contrast, normally captures the referred-to value.
bool nonowning(QualType type) {
    auto record = type.getNonReferenceType()->getAsCXXRecordDecl();
    if (!record || !record->isInStdNamespace())
        return false;
    auto name = record->getName();
    return name == "reference_wrapper" || name == "basic_string_view" || name == "span";
}

enum class Handle { Escape, Work, Producer, Scope, Thread, JoiningThread, Future, StarThread };

struct Risk {
    SourceLocation capture;
    SourceLocation launch;
    VarDecl const* local;
    VarDecl const* handle;
    Expr const* operation;
    Handle kind;
    std::string name;
};

using Jobs = std::map<Stmt const*, std::vector<Risk>>;
using Owners = std::map<Expr const*, VarDecl const*>;

void collect(Jobs& jobs, Stmt const* site, Expr const* arg, Handle kind, VarDecl const* handle,
             Expr const* operation) {
    auto lambda = closure(arg);
    if (!lambda)
        return;
    auto init = lambda->capture_init_begin();
    for (auto const& capture : lambda->captures()) {
        auto value = *init++;
        if (capture.getCaptureKind() == LCK_This) {
            jobs[site].push_back({capture.getLocation(), site->getBeginLoc(), nullptr, handle,
                                  operation, kind, "this"});
            continue;
        }
        if (!capture.capturesVariable())
            continue;
        auto var = dyn_cast<VarDecl>(capture.getCapturedVar());
        if (!var)
            continue;
        VarDecl const* local = var;
        if (lambda->isInitCapture(&capture))
            local = variable(value);
        if (capture.getCaptureKind() != LCK_ByRef && !nonowning(var->getType())) {
            auto address = dyn_cast_or_null<UnaryOperator>(strip(value));
            if (!address || address->getOpcode() != UO_AddrOf)
                continue;
            local = variable(address->getSubExpr());
            if (!local || !local->hasLocalStorage())
                continue;
        }
        jobs[site].push_back({capture.getLocation(), site->getBeginLoc(), local, handle, operation,
                              kind, var->getNameAsString()});
    }
}

void launches(Jobs& jobs, Stmt const* site, Owners const& owners) {
    if (auto ret = dyn_cast<ReturnStmt>(site)) {
        collect(jobs, site, ret->getRetValue(), Handle::Escape, nullptr, nullptr);
        return;
    }
    auto expr = dyn_cast<Expr>(site);
    if (!expr)
        return;
    auto pos = owners.find(expr);
    auto handle = pos == owners.end() ? nullptr : pos->second;
    if (auto ctor = dyn_cast<CXXConstructExpr>(expr)) {
        auto type = ctor->getConstructor()->getParent();
        if (!ctor->getNumArgs() || !type->isInStdNamespace())
            return;
        if (type->getName() == "thread" || type->getName() == "jthread")
            collect(jobs, site, ctor->getArg(0), type->getName() == "thread" ? Handle::Thread : Handle::JoiningThread,
                    handle, expr);
        return;
    }
    auto call = dyn_cast<CallExpr>(expr);
    auto fn = call ? call->getDirectCallee() : nullptr;
    if (!fn || !fn->getIdentifier())
        return;
    auto name = fn->getName();
    Handle kind;
    unsigned first = 0;
    if (name == "async" && fn->isInStdNamespace()) {
        kind = Handle::Future;
    } else if (auto method = dyn_cast<CXXMethodDecl>(fn)) {
        auto owner = method->getParent();
        if (!owner->getIdentifier())
            return;
        auto type = owner->getName();
        if (type == "WorkerPool" && (name == "add_work" || name == "add_producer"))
            kind = name == "add_work" ? Handle::Work : Handle::Producer;
        else if (type == "Thread" && name == "invoke") {
            first = 1;
            kind = Handle::StarThread;
        } else if (type == "Task" && name == "defer") {
            kind = Handle::Escape;
        } else if (name == "submit" && (type == "ExecutionScope" || type == "Submission")) {
            kind = Handle::Scope;
            auto member = dyn_cast<CXXMemberCallExpr>(call);
            auto object = member ? strip(member->getImplicitObjectArgument()) : nullptr;
            if (auto sub = dyn_cast_or_null<CXXMemberCallExpr>(object); sub && sub->getMethodDecl() &&
                sub->getMethodDecl()->getIdentifier() && sub->getMethodDecl()->getName() == "submission")
                object = sub->getImplicitObjectArgument();
            handle = variable(object);
        } else
            return;
    } else
        return;
    for (unsigned i = first; i < call->getNumArgs(); ++i)
        collect(jobs, site, call->getArg(i), kind, handle, expr);
}

bool completes(Risk const& risk, CXXMemberCallExpr const& call) {
    auto method = call.getMethodDecl();
    if (!method || !method->getIdentifier())
        return false;
    auto object = strip(call.getImplicitObjectArgument());
    if (object != risk.operation && (!risk.handle || variable(object) != risk.handle))
        return false;
    auto name = method->getName();
    switch (risk.kind) {
    case Handle::Work:
    case Handle::StarThread: return name == "finish";
    case Handle::Producer: return name == "get";
    case Handle::Scope: return name == "join" || name == "stop_and_join";
    case Handle::Future: return name == "get" || name == "wait";
    case Handle::Thread:
    case Handle::JoiningThread: return name == "join";
    case Handle::Escape: return false;
    }
    return false;
}

class AsyncCapture final : public tidy::ClangTidyCheck {
public:
    using ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(MatchFinder* finder) override {
        finder->addMatcher(functionDecl(isExpansionInMainFile(), isDefinition(),
            hasBody(stmt(hasDescendant(lambdaExpr())))).bind("fn"), this);
    }

    void check(MatchFinder::MatchResult const& match) override {
        auto fn = match.Nodes.getNodeAs<FunctionDecl>("fn");
        CFG::BuildOptions options;
        options.setAllAlwaysAdd();
        options.AddLifetime = true;
        options.AddImplicitDtors = true;
        auto cfg = CFG::buildCFG(fn, fn->getBody(), match.Context, options);
        if (!cfg)
            return;
        Owners owners;
        for (auto block : *cfg)
            for (auto element : *block)
                if (auto node = element.getAs<CFGStmt>())
                    if (auto decl = dyn_cast<DeclStmt>(node->getStmt()); decl && decl->isSingleDecl())
                        if (auto var = dyn_cast<VarDecl>(decl->getSingleDecl()); var && var->hasInit())
                            owners[strip(var->getInit())] = var;
        Jobs jobs;
        for (auto block : *cfg)
            for (auto element : *block)
                if (auto node = element.getAs<CFGStmt>())
                    launches(jobs, node->getStmt(), owners);
        if (jobs.empty())
            return;

        // Union at joins: one path bypassing completion is enough for review.
        using Pending = std::set<Risk const*>;
        std::vector<Pending> inputs(cfg->getNumBlockIDs());
        std::vector<bool> visited(inputs.size());
        std::deque<CFGBlock const*> queue{&cfg->getEntry()};
        Pending escaped;
        while (!queue.empty()) {
            auto block = queue.front();
            queue.pop_front();
            auto pending = inputs[block->getBlockID()];
            for (auto element : *block) {
                if (auto end = element.getAs<CFGLifetimeEnds>())
                    for (auto risk : pending)
                        if (end->getVarDecl() == risk->local)
                            escaped.insert(risk);
                if (auto dtor = element.getAs<CFGAutomaticObjDtor>())
                    std::erase_if(pending, [&](auto risk) {
                        if (dtor->getVarDecl() != risk->handle)
                            return false;
                        // A Submission token does not own or join its parent scope.
                        if (risk->kind == Handle::Scope) {
                            auto record = risk->handle->getType()->getAsCXXRecordDecl();
                            return record && record->getName() == "ExecutionScope";
                        }
                        return risk->kind == Handle::JoiningThread || risk->kind == Handle::Future ||
                               risk->kind == Handle::StarThread;
                    });
                auto node = element.getAs<CFGStmt>();
                if (!node)
                    continue;
                auto stmt = node->getStmt();
                if (auto it = jobs.find(stmt); it != jobs.end())
                    for (auto const& risk : it->second)
                        pending.insert(&risk);
                if (auto call = dyn_cast<CXXMemberCallExpr>(stmt)) {
                    if (auto method = call->getMethodDecl(); method && method->getIdentifier() && method->getName() == "detach")
                        for (auto risk : pending)
                            if (risk->handle && variable(call->getImplicitObjectArgument()) == risk->handle)
                                escaped.insert(risk);
                    std::erase_if(pending, [&](auto risk) { return completes(*risk, *call); });
                }
                if (auto ret = dyn_cast<ReturnStmt>(stmt)) {
                    auto result = strip(ret->getRetValue());
                    if (auto ctor = dyn_cast_or_null<CXXConstructExpr>(result);
                        ctor && ctor->getConstructor()->isCopyOrMoveConstructor())
                        result = ctor->getArg(0);
                    for (auto risk : pending)
                        if (risk->handle && variable(result) == risk->handle)
                            escaped.insert(risk);
                }
            }
            if (block == &cfg->getExit())
                escaped.insert(pending.begin(), pending.end());
            for (CFGBlock const* next : block->succs()) {
                if (!next)
                    continue;
                auto id = next->getBlockID();
                auto count = inputs[id].size();
                inputs[id].insert(pending.begin(), pending.end());
                if (!visited[id] || count != inputs[id].size()) {
                    visited[id] = true;
                    queue.push_back(next);
                }
            }
        }
        for (auto risk : escaped) {
            diag(risk->capture, "non-owning capture '%0' may escape its lifetime; retain ownership or ensure completion") << risk->name;
            diag(risk->launch, "callable may escape here", DiagnosticIDs::Note);
            if (risk->local)
                diag(risk->local->getLocation(), "captured storage declared here", DiagnosticIDs::Note);
        }
    }
};

class AsyncModule final : public tidy::ClangTidyModule {
    void addCheckFactories(tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<AsyncCapture>("asterbound-async-capture");
    }
};

tidy::ClangTidyModuleRegistry::Add<AsyncModule> registration("asterbound-async", "Asynchronous captures");
} // namespace
