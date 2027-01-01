// Intraprocedural Lua C API review. Heights are relative to function entry.
#include <clang-tidy/ClangTidyCheck.h>
#include <clang-tidy/ClangTidyModule.h>
#include <clang-tidy/ClangTidyModuleRegistry.h>
#include <clang/Analysis/CFG.h>
#include <llvm/ADT/SmallBitVector.h>
#include <map>
#include <optional>

namespace {
using namespace clang;
using namespace clang::ast_matchers;

VarDecl const* variable(Expr const* expr) {
    expr = expr->IgnoreParenImpCasts();
    if (auto op = dyn_cast<UnaryOperator>(expr); op && (op->getOpcode() == UO_AddrOf || op->getOpcode() == UO_Deref))
        expr = op->getSubExpr()->IgnoreParenImpCasts();
    auto ref = dyn_cast<DeclRefExpr>(expr);
    return ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
}

llvm::StringRef api(CallExpr const& call) {
    auto fn = call.getDirectCallee();
    if (!fn || !fn->getIdentifier() || !fn->isExternC() || !call.getNumArgs() || !fn->getNumParams())
        return {};
    auto type = fn->getParamDecl(0)->getType()->getPointeeType();
    auto record = type.isNull() ? nullptr : type->getAsRecordDecl();
    return record && record->getName() == "lua_State" ? fn->getName() : llvm::StringRef{};
}

using Height = std::int64_t;
struct Slot {
    Height index;
    SourceLocation removed;
};
struct Stack {
    std::optional<Height> top = 0;
    std::map<VarDecl const*, Height> saved;
    std::map<VarDecl const*, Slot> strings;
    SourceLocation change;

    void resize(std::optional<Height> next, SourceLocation site) {
        change = site;
        for (auto& [_, slot] : strings)
            if (next && slot.index > *next && slot.removed.isInvalid())
                slot.removed = site;
        if (!next)
            strings.clear();
        top = next;
    }

    void apply(CallExpr const& call, llvm::StringRef name, ASTContext& context) {
        auto loc = call.getExprLoc();
        auto constant = [&](unsigned i) -> std::optional<Height> {
            if (i >= call.getNumArgs() || call.getArg(i)->isValueDependent())
                return {};
            auto value = call.getArg(i)->getIntegerConstantExpr(context);
            if (value && value->isSignedIntN(32))
                return value->getSExtValue();
            return {};
        };
        if (name == "lua_close") {
            for (auto& [_, slot] : strings)
                if (slot.removed.isInvalid())
                    slot.removed = loc;
            top.reset();
            saved.clear();
            return;
        }
        if (name == "lua_settop" && call.getNumArgs() == 2) {
            if (auto it = saved.find(variable(call.getArg(1))); it != saved.end())
                return resize(it->second, loc);
            auto n = constant(1);
            if (n && *n < 0 && top)
                return resize(*top + *n + 1, loc);
            if (!n || *n < 0)
                return resize({}, loc);
            if (*n == 0)
                for (auto& [_, slot] : strings)
                    if (slot.removed.isInvalid())
                        slot.removed = loc;
            if (*n > 0)
                strings.clear();
            top.reset();
            return;
        }
        if (!top || name == "lua_gettop" || name.starts_with("lua_to") || name.starts_with("lua_is") ||
            name == "lua_type" || name == "lua_rawlen" || name == "lua_absindex" || name == "lua_checkstack")
            return;
        if (name == "lua_pushcclosure" || name == "lua_concat") {
            auto count = constant(name == "lua_concat" ? 1 : 2);
            if (!count || *count < 0)
                return resize({}, loc);
            resize(*top - *count, loc);
            return resize(*top + 1, loc);
        }
        if (name.starts_with("lua_push") || name == "lua_createtable" || name == "lua_getfield" ||
            name == "lua_getglobal" || name == "lua_geti" || name == "lua_rawgeti" ||
            name == "lua_newuserdatauv" || name == "lua_newthread")
            return resize(*top + 1, loc);
        if (name == "lua_setfield" || name == "lua_setglobal" || name == "lua_seti" ||
            name == "lua_rawseti" || name == "lua_setmetatable" || name == "luaL_ref")
            return resize(*top - 1, loc);
        if (name == "lua_settable" || name == "lua_rawset")
            return resize(*top - 2, loc);
        resize({}, loc);
    }
};

struct Path {
    CFGBlock const* block;
    llvm::SmallBitVector seen;
    std::map<VarDecl const*, Stack> states;
    SourceLocation exit;
};

class LuaStackCheck final : public tidy::ClangTidyCheck {
public:
    using ClangTidyCheck::ClangTidyCheck;
    void registerMatchers(MatchFinder* finder) override {
        finder->addMatcher(functionDecl(isExpansionInMainFile(), isDefinition(),
            hasBody(stmt(hasDescendant(callExpr(callee(functionDecl(matchesName("::luaL?_"))))))))
            .bind("fn"), this);
    }

    void check(MatchFinder::MatchResult const& match) override {
        auto fn = match.Nodes.getNodeAs<FunctionDecl>("fn");
        CFG::BuildOptions options;
        options.setAllAlwaysAdd();
        options.AddImplicitDtors = true;
        auto cfg = CFG::buildCFG(fn, fn->getBody(), match.Context, options);
        if (!cfg)
            return;
        // C callbacks return a count of results, not a balanced host stack.
        bool callback = fn->getReturnType()->isIntegerType() && fn->getNumParams() == 1 &&
                        fn->getParamDecl(0)->getType()->isPointerType();
        std::map<VarDecl const*, std::pair<Height, SourceLocation>> exits;
        std::vector<Path> work{{&cfg->getEntry(), llvm::SmallBitVector(cfg->getNumBlockIDs()), {}, fn->getBody()->getEndLoc()}};
        for (auto param : fn->parameters()) {
            auto type = param->getType()->getPointeeType();
            auto record = type.isNull() ? nullptr : type->getAsRecordDecl();
            if (record && record->getName() == "lua_State")
                work.front().states.try_emplace(param);
        }
        // Bound branch expansion and never extrapolate loop iteration counts.
        unsigned budget = 8 * cfg->getNumBlockIDs();
        while (!work.empty() && budget--) {
            auto path = std::move(work.back());
            work.pop_back();
            auto block = path.block;
            path.seen.set(block->getBlockID());
            for (auto element : *block) {
                if (auto dtor = element.getAs<CFGAutomaticObjDtor>())
                    for (auto& [_, stack] : path.states)
                        if (auto it = stack.saved.find(dtor->getVarDecl()); it != stack.saved.end())
                            stack.resize(it->second, dtor->getVarDecl()->getLocation());
                if (auto node = element.getAs<CFGStmt>())
                    visit(path, node->getStmt(), *match.Context);
            }
            if (!callback && block == &cfg->getExit())
                for (auto param : fn->parameters()) {
                    if (!path.states.contains(param))
                        continue;
                    auto& stack = path.states.at(param);
                    if (!stack.top)
                        continue;
                    auto [it, first] = exits.try_emplace(param, *stack.top, path.exit);
                    if (!first && it->second.first != *stack.top) {
                        diag(path.exit, "Lua stack '%0' has different exit deltas (%1 vs %2)")
                            << param->getName() << *stack.top << it->second.first;
                        diag(it->second.second, "other exit path", DiagnosticIDs::Note);
                        if (stack.change.isValid())
                            diag(stack.change, "last stack change", DiagnosticIDs::Note);
                    }
                }
            for (CFGBlock const* next : block->succs())
                if (next && !path.seen.test(next->getBlockID())) {
                    path.block = next;
                    work.push_back(path);
                }
        }
    }

private:
    void visit(Path& path, Stmt const* stmt, ASTContext& context) {
        if (isa<ReturnStmt, CXXThrowExpr>(stmt))
            path.exit = stmt->getBeginLoc();
        if (auto call = dyn_cast<CallExpr>(stmt)) {
            auto name = api(*call);
            for (unsigned i = 0; i < call->getNumArgs(); ++i) {
                auto state = variable(call->getArg(i));
                if (!state)
                    continue;
                if (!i && !name.empty())
                    path.states[state].apply(*call, name, context);
                else if (auto it = path.states.find(state); it != path.states.end())
                    it->second.resize({}, call->getExprLoc());
            }
        }
        if (auto decl = dyn_cast<DeclStmt>(stmt); decl && decl->isSingleDecl()) {
            auto var = dyn_cast<VarDecl>(decl->getSingleDecl());
            if (!var || !var->hasInit())
                return;
            auto init = var->getInit()->IgnoreParenImpCasts();
            if (auto ctor = dyn_cast<CXXConstructExpr>(init); ctor && ctor->getNumArgs() == 1 &&
                ctor->getConstructor()->getParent()->getQualifiedNameAsString() == "Star::lua_detail::LuaStackRestore") {
                if (auto state = variable(ctor->getArg(0))) {
                    auto& stack = path.states[state];
                    if (stack.top)
                        stack.saved[var] = *stack.top;
                }
            }
            auto call = dyn_cast<CallExpr>(init);
            if (!call || api(*call).empty())
                return;
            auto state = variable(call->getArg(0));
            if (!state)
                return;
            auto& stack = path.states[state];
            if (!stack.top)
                return;
            if (api(*call) == "lua_gettop")
                stack.saved[var] = *stack.top;
            if (api(*call) == "lua_tolstring" && call->getNumArgs() >= 2 && !call->getArg(1)->isValueDependent()) {
                auto index = call->getArg(1)->getIntegerConstantExpr(context);
                if (index && index->isSignedIntN(32) && index->isNegative() && index->getSExtValue() > -1000)
                    stack.strings[var] = {*stack.top + index->getSExtValue() + 1, {}};
            }
        }
        if (auto op = dyn_cast<BinaryOperator>(stmt); op && op->isAssignmentOp())
            for (auto& [_, stack] : path.states) {
                auto var = variable(op->getLHS());
                stack.strings.erase(var);
                stack.saved.erase(var);
            }
        if (auto cast = dyn_cast<ImplicitCastExpr>(stmt); cast && cast->getCastKind() == CK_LValueToRValue) {
            // *s reads both the pointer and the character. Diagnose only the pointer load.
            auto ref = dyn_cast<DeclRefExpr>(cast->getSubExpr()->IgnoreParens());
            auto var = ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
            if (!var)
                return;
            for (auto const& [_, stack] : path.states)
                if (auto it = stack.strings.find(var); it != stack.strings.end() && it->second.removed.isValid()) {
                    diag(cast->getExprLoc(), "Lua string '%0' used after losing its stack root") << var->getName();
                    diag(it->second.removed, "stack root removed here", DiagnosticIDs::Note);
                    diag(var->getLocation(), "string borrowed here", DiagnosticIDs::Note);
                }
        }
    }
};
class LuaModule final : public tidy::ClangTidyModule {
    void addCheckFactories(tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<LuaStackCheck>("asterbound-lua-stack");
    }
};
tidy::ClangTidyModuleRegistry::Add<LuaModule> registration("asterbound-lua", "Lua stack lifetime");
} // namespace
