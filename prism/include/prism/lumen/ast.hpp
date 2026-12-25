#pragma once

#include "prism/compiler/source.hpp"
#include "prism/ir/compiled_package_ir.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace prism::lumen {

enum class TokenKind : std::uint8_t {
    Identifier = 0,
    Keyword,
    StringLiteral,
    StringInterpHead,
    StringInterpMid,
    StringInterpTail,
    NumberLiteral,
    ColorLiteral,
    ThemeToken,
    EnumLiteral,
    OpenBrace,
    CloseBrace,
    OpenParen,
    CloseParen,
    OpenBracket,
    CloseBracket,
    Less,
    Greater,
    LessEqual,
    GreaterEqual,
    Equal,
    EqualEqual,
    BangEqual,
    Bang,
    AndAnd,
    OrOr,
    Pipe,
    Arrow,
    ColonColon,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Question,
    Colon,
    Comma,
    Dot,
    Semicolon,
    At,
    EndOfFile,
};

enum class Keyword : std::uint8_t {
    None = 0,
    Use,
    As,
    Pub,
    Struct,
    Const,
    Preset,
    Component,
    View,
    App,
    Preview,
    Theme,
    Motion,
    State,
    Local,
    Actions,
    Regions,
    Layout,
    On,
    FocusRing,
    Enter,
    Exit,
    Behavior,
    Channel,
    Using,
    Attach,
    Watch,
    Let,
    Index,
    Count,
    Self,
    Parent,
    Child,
    Ref,
    Follow,
    Hysteresis,
    SnapOnEnter,
    If,
    Else,
    For,
    In,
    Where,
    Key,
    SharedKey,
    Set,
    Toggle,
    True,
    False,
    Asset,
    List,
    Model,
    Models,
    Query,
    Pager,
    Order,
    By,
    Asc,
    Desc,
    Page,
    Size,
};

enum class BuiltinRoot : std::uint8_t {
    State = 0,
    Actions,
    Models,
};

enum class SpecialArgKind : std::uint8_t {
    None = 0,
    Preset,
    Key,
    SharedKey,
    Ref,
};

struct Token {
    TokenKind kind{TokenKind::EndOfFile};
    Keyword keyword{Keyword::None};
    std::string text;
    double number_value{0.0};
    std::uint32_t color_rgba{0};
    compiler::SourceSpan span{};
};

struct TypeRef {
    std::string name;
    bool is_list{false};
    std::optional<std::string> element_type;
    compiler::SourceSpan span{};
};

struct Expr;
using ExprPtr = std::shared_ptr<const Expr>;

enum class UnaryOp : std::uint8_t {
    Not = 0,
    Neg,
};

enum class BinaryOp : std::uint8_t {
    Or = 0,
    And,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
};

struct LiteralExpr {
    std::variant<double, bool, std::string, std::uint32_t> value;
    bool is_color{false};
};

struct ThemeTokenExpr {
    std::string name;
};

struct BuiltinRootExpr {
    BuiltinRoot root{BuiltinRoot::State};
};

struct EnumLiteralExpr {
    std::string name;
};

struct AssetExpr {
    std::string path;
};

struct GradientExpr {
    std::string spec;
    bool uses_theme_token{false};
};

struct IdentExpr {
    std::string name;
};

struct MemberExpr {
    ExprPtr object;
    std::string member;
};

struct CallExpr {
    ExprPtr callee;
    std::vector<ExprPtr> args;
};

struct UnaryExpr {
    UnaryOp op{UnaryOp::Not};
    ExprPtr operand;
};

struct BinaryExpr {
    BinaryOp op{BinaryOp::Add};
    ExprPtr lhs;
    ExprPtr rhs;
};

struct TernaryExpr {
    ExprPtr condition;
    ExprPtr then_expr;
    ExprPtr else_expr;
};

struct StringInterpExpr {
    std::vector<std::string> literals;
    std::vector<ExprPtr> parts;
};

struct LocalMutationExpr {
    ir::LocalMutationKind kind{ir::LocalMutationKind::Set};
    std::string target_slot;
    ExprPtr value;
};

struct ListLiteralExpr {
    std::vector<ExprPtr> elements;
};

struct Expr {
    std::variant<LiteralExpr, ThemeTokenExpr, BuiltinRootExpr, EnumLiteralExpr, AssetExpr,
                 GradientExpr, IdentExpr, MemberExpr, CallExpr, UnaryExpr, BinaryExpr, TernaryExpr,
                 StringInterpExpr, LocalMutationExpr, ListLiteralExpr>
        data;
    compiler::SourceSpan span{};
};

struct PropArg {
    std::string name; // Empty for positional argument
    SpecialArgKind special{SpecialArgKind::None};
    ExprPtr value;
    compiler::SourceSpan span{};
};

struct MotionRule {
    std::vector<std::string> properties;
    std::string motion_name;
    compiler::SourceSpan span{};
};

struct StateRuleAst {
    std::string trigger;
    std::vector<PropArg> properties;
    compiler::SourceSpan span{};
};

struct FocusRingAst {
    std::vector<PropArg> properties;
    compiler::SourceSpan span{};
};

struct LifecyclePoseAst {
    std::vector<PropArg> properties;
    compiler::SourceSpan span{};
};

struct AttachAst {
    std::string behavior_name;
    std::vector<PropArg> args;
    compiler::SourceSpan span{};
};

struct WatchAst {
    ExprPtr condition;
    ExprPtr action;
    compiler::SourceSpan span{};
};

struct BehaviorHysteresisAst {
    std::vector<PropArg> properties;
    compiler::SourceSpan span{};
};

struct BehaviorChannelAst {
    std::string name;
    ExprPtr target_expr;
    ExprPtr motion_expr;
    bool is_follow{false};
    ExprPtr follow_ratio_expr;
    ExprPtr follow_damping_expr;
    ExprPtr snap_on_enter_expr;
    compiler::SourceSpan span{};
};

struct BehaviorLetAst {
    std::string name;
    ExprPtr value;
    compiler::SourceSpan span{};
};

struct BehaviorAssignAst {
    std::string target_var;
    std::string property;
    ExprPtr value;
    compiler::SourceSpan span{};
};

struct BehaviorChildBlockAst {
    std::string child_var;
    ExprPtr where_expr;
    std::vector<BehaviorLetAst> lets;
    std::vector<BehaviorAssignAst> assigns;
    compiler::SourceSpan span{};
};

struct UiNode;
using UiNodePtr = std::shared_ptr<const UiNode>;

struct ElementNode {
    std::string name;
    std::vector<PropArg> args;
    std::vector<MotionRule> motions;
    std::optional<LifecyclePoseAst> enter_pose;
    std::optional<LifecyclePoseAst> exit_pose;
    std::vector<AttachAst> attaches;
    std::vector<WatchAst> watches;
    std::vector<UiNodePtr> children;
};

struct ConditionalNode {
    ExprPtr condition;
    std::vector<UiNodePtr> then_children;
    std::vector<UiNodePtr> else_children;
};

struct ForLoopNode {
    std::string item_name;
    std::string index_name;
    std::string count_name;
    ExprPtr list_expr;
    ExprPtr filter_expr;
    ExprPtr key_expr;
    std::vector<UiNodePtr> body;
};

struct UiNode {
    std::variant<ElementNode, ConditionalNode, ForLoopNode> data;
    compiler::SourceSpan span{};
};

struct UseDecl {
    std::string target;
    std::string alias;
    std::vector<std::string> imported_names;
    compiler::SourceSpan span{};
};

struct StructFieldAst {
    std::string name;
    TypeRef type;
    compiler::SourceSpan span{};
};

struct StructDecl {
    bool is_public{false};
    std::string name;
    std::vector<StructFieldAst> fields;
    compiler::SourceSpan span{};
};

struct ConstDecl {
    bool is_public{false};
    std::string name;
    TypeRef type;
    ExprPtr value;
    compiler::SourceSpan span{};
};

struct PresetDecl {
    bool is_public{false};
    std::string name;
    std::string base_preset;
    std::vector<PropArg> properties;
    std::vector<StateRuleAst> states;
    std::vector<MotionRule> motions;
    std::optional<FocusRingAst> focus_ring;
    std::optional<LifecyclePoseAst> enter_pose;
    std::optional<LifecyclePoseAst> exit_pose;
    compiler::SourceSpan span{};
};

struct ParamAst {
    std::string name;
    TypeRef type;
    ExprPtr default_value;
    compiler::SourceSpan span{};
};

struct ComponentDecl {
    bool is_public{false};
    std::string name;
    std::vector<ParamAst> params;
    UiNodePtr root;
    compiler::SourceSpan span{};
};

struct ViewDecl {
    bool is_public{false};
    std::string name;
    UiNodePtr root;
    compiler::SourceSpan span{};
};

struct StateFieldAst {
    bool is_local{false};
    std::string name;
    TypeRef type;
    ExprPtr initial_value;
    compiler::SourceSpan span{};
};

struct ActionDeclAst {
    std::string name;
    std::vector<ParamAst> params;
    compiler::SourceSpan span{};
};

struct RegionDeclAst {
    std::string name;
    std::string target_module;
    std::string target_view;
    ir::RegionPhase phase{ir::RegionPhase::Critical};
    compiler::SourceSpan span{};
};

struct ModelQueryAst {
    std::string name;
    std::string source_name;
    ExprPtr where_expr;
    ExprPtr order_by_expr;
    bool order_desc{false};
    compiler::SourceSpan span{};
};

struct ModelPagerAst {
    std::string name;
    std::string source_name;
    ExprPtr page_expr;
    ExprPtr page_size_expr;
    compiler::SourceSpan span{};
};

struct ModelDecl {
    bool is_public{false};
    std::string name;
    TypeRef items_type;
    std::string key_field;
    std::vector<ModelQueryAst> queries;
    std::vector<ModelPagerAst> pagers;
    compiler::SourceSpan span{};
};

struct AppModelBindingAst {
    std::string alias;
    std::string target_module;
    std::string model_name;
    compiler::SourceSpan span{};
};

struct AppDecl {
    std::string name;
    std::vector<AppModelBindingAst> models;
    std::vector<StateFieldAst> state_fields;
    std::vector<ActionDeclAst> actions;
    std::vector<RegionDeclAst> regions;
    UiNodePtr layout_root;
    compiler::SourceSpan span{};
};

struct BehaviorDecl {
    bool is_public{false};
    std::string name;
    std::vector<ParamAst> params;
    std::vector<std::string> target_kinds;
    std::optional<BehaviorHysteresisAst> hysteresis;
    std::vector<BehaviorChannelAst> channels;
    std::vector<BehaviorLetAst> lets;
    std::vector<BehaviorAssignAst> assigns;
    std::vector<BehaviorChildBlockAst> child_blocks;
    std::vector<WatchAst> watches;
    compiler::SourceSpan span{};
};

struct PreviewDecl {
    std::string name;
    UiNodePtr root;
    compiler::SourceSpan span{};
};

using TopLevelDecl = std::variant<StructDecl, ConstDecl, PresetDecl, ComponentDecl, ViewDecl,
                                  BehaviorDecl, ModelDecl, AppDecl, PreviewDecl>;

struct ModuleAst {
    compiler::SourceOrigin origin;
    std::vector<UseDecl> uses;
    std::vector<TopLevelDecl> declarations;
};

} // namespace prism::lumen
