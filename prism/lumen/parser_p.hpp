#pragma once

#include "prism/compiler/source.hpp"
#include "prism/lumen/ast.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace prism::lumen {

class LumenParser {
public:
    LumenParser(std::vector<Token> tokens, compiler::SourceOrigin origin = {});

    ModuleAst ParseModule();

private:
    const Token &Peek(std::size_t lookahead = 0) const noexcept;
    const Token &Advance() noexcept;
    bool Check(TokenKind kind) const noexcept;
    bool CheckKeyword(Keyword kw) const noexcept;
    bool Match(TokenKind kind) noexcept;
    bool MatchKeyword(Keyword kw) noexcept;
    const Token &Expect(TokenKind kind, std::string_view message);
    const Token &ExpectKeyword(Keyword kw, std::string_view message);
    std::string ExpectIdentifierOrKeywordName(std::string_view message);
    std::string ExpectBindableName(std::string_view message);
    [[noreturn]] void ErrorAt(const Token &token, std::string message) const;

    UseDecl ParseUse();
    std::string ParseUsePath();
    TypeRef ParseTypeRef();
    std::vector<ParamAst> ParseParamList();

    StructDecl ParseStruct(bool is_public, compiler::SourcePosition start);
    ConstDecl ParseConst(bool is_public, compiler::SourcePosition start);
    PresetDecl ParsePreset(bool is_public, compiler::SourcePosition start);
    ComponentDecl ParseComponent(bool is_public, compiler::SourcePosition start);
    ViewDecl ParseView(bool is_public, compiler::SourcePosition start);
    BehaviorDecl ParseBehavior(bool is_public, compiler::SourcePosition start);
    ModelDecl ParseModel(bool is_public, compiler::SourcePosition start);
    ModelQueryAst ParseModelQuery();
    ModelPagerAst ParseModelPager();
    void ParseAppModels(std::vector<AppModelBindingAst> &out_models);
    AppDecl ParseApp(compiler::SourcePosition start);
    PreviewDecl ParsePreview(compiler::SourcePosition start);

    MotionRule ParseMotionRule();
    StateRuleAst ParseStateRule();
    FocusRingAst ParseFocusRing();
    LifecyclePoseAst ParseLifecyclePose(Keyword keyword);
    AttachAst ParseAttach();
    WatchAst ParseWatch();
    BehaviorHysteresisAst ParseBehaviorHysteresis();
    BehaviorChannelAst ParseBehaviorChannel();
    BehaviorLetAst ParseBehaviorLet();
    BehaviorAssignAst ParseBehaviorAssign();
    BehaviorChildBlockAst ParseBehaviorChildBlock();
    std::vector<PropArg> ParsePropArgs(TokenKind closing_token);
    std::string ParsePropKeyName();

    UiNodePtr ParseUiNode();
    std::vector<UiNodePtr> ParseUiBlock();
    UiNodePtr ParseElementNode();
    UiNodePtr ParseConditionalNode();
    UiNodePtr ParseForLoopNode();

    ExprPtr ParseExpr();
    ExprPtr ParseTernary();
    ExprPtr ParseOr();
    ExprPtr ParseAnd();
    ExprPtr ParseEquality();
    ExprPtr ParseComparison();
    ExprPtr ParseAdditive();
    ExprPtr ParseMultiplicative();
    ExprPtr ParseUnary();
    ExprPtr ParsePostfix();
    ExprPtr ParsePrimary();
    ExprPtr ParseNumberPrimary();
    ExprPtr ParseStringPrimary();
    ExprPtr ParseColorPrimary();
    ExprPtr ParseThemePrimary();
    ExprPtr ParseEnumPrimary();
    ExprPtr ParseParenPrimary();
    ExprPtr ParseListPrimary();
    ExprPtr ParseIdentPrimary();
    ExprPtr ParseGradientPrimary(const Token &fn_tok);
    ExprPtr ParseBoolPrimary();
    ExprPtr ParseAssetPrimary();
    ExprPtr ParseBuiltinRootPrimary();
    ExprPtr ParseStringInterp();
    ExprPtr ParseLocalMutation(ir::LocalMutationKind kind);

    std::vector<Token> tokens_;
    compiler::SourceOrigin origin_;
    std::size_t cursor_{0};
    std::size_t expr_depth_{0};
};

} // namespace prism::lumen
