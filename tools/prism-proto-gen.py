#!/usr/bin/env python3
"""Project Prism declarative protocol IDL (.pidl) compiler and C++20 code generator.

Generates two zero-drift headers per .pidl service definition:
  1. prism/protocols/<stem>.hpp            - C++20 DTOs, Method/Topic enums, JSON codecs
  2. prism/protocols/<stem>_descriptor.hpp - prismd Broker MethodDescriptor & JSON Schema table
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Set, Tuple


SERVICE_NAME_RE = re.compile(r"^[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*)+$")
IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
CPP_NS_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)*$")

INT_BOUNDS: Dict[str, Tuple[int, int, str]] = {
    "u8": (0, (1 << 8) - 1, "std::uint8_t"),
    "u16": (0, (1 << 16) - 1, "std::uint16_t"),
    "u32": (0, (1 << 32) - 1, "std::uint32_t"),
    "u64": (0, (1 << 64) - 1, "std::uint64_t"),
    "i32": (-(1 << 31), (1 << 31) - 1, "std::int32_t"),
    "i64": (-(1 << 63), (1 << 63) - 1, "std::int64_t"),
}

PRIMITIVE_TYPES: Dict[str, str] = {
    "bool": "bool",
    "f64": "double",
    "string": "std::string",
    **{k: v[2] for k, v in INT_BOUNDS.items()},
}

CPP_RESERVED_KEYWORDS: Set[str] = {
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break",
    "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept",
    "const", "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await",
    "co_return", "co_yield", "decltype", "default", "delete", "do", "double", "dynamic_cast",
    "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto",
    "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq",
    "nullptr", "operator", "or", "or_eq", "private", "protected", "public", "register",
    "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static",
    "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local",
    "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using",
    "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq",
}


class PidlError(Exception):
    def __init__(self, path: str, line: int, col: int, message: str):
        super().__init__(f"{path}:{line}:{col}: error: {message}")
        self.path = path
        self.line = line
        self.col = col
        self.message = message


def fnv1a_32(text: str) -> int:
    h = 2166136261
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return 1 if h == 0 else h


@dataclass(frozen=True)
class Token:
    kind: str  # IDENT, INT, FLOAT, STRING, DOC, ARROW, SYM, EOF
    text: str
    line: int
    col: int


class Lexer:
    def __init__(self, path: str, source: str):
        self.path = path
        self.src = source
        self.n = len(source)
        self.pos = 0
        self.line = 1
        self.col = 1

    def _peek(self, offset: int = 0) -> str:
        idx = self.pos + offset
        return self.src[idx] if idx < self.n else ""

    def _advance(self) -> str:
        ch = self.src[self.pos]
        self.pos += 1
        if ch == "\n":
            self.line += 1
            self.col = 1
        else:
            self.col += 1
        return ch

    def tokenize(self) -> List[Token]:
        tokens: List[Token] = []
        while self.pos < self.n:
            ch = self._peek()
            if ch in " \t\r\n":
                self._advance()
                continue

            if ch == "/" and self._peek(1) == "/":
                start_line, start_col = self.line, self.col
                self._advance()
                self._advance()
                is_doc = self._peek() == "/" and self._peek(1) != "/"
                if is_doc:
                    self._advance()
                buf: List[str] = []
                while self.pos < self.n and self._peek() != "\n":
                    buf.append(self._advance())
                if is_doc:
                    tokens.append(Token("DOC", "".join(buf).strip(), start_line, start_col))
                continue

            if ch == "-" and self._peek(1) == ">":
                tokens.append(Token("ARROW", "->", self.line, self.col))
                self._advance()
                self._advance()
                continue

            if ch in "{}()<>:,;=.":
                tokens.append(Token("SYM", ch, self.line, self.col))
                self._advance()
                continue

            if ch == '"':
                tokens.append(self._read_string())
                continue

            if ch.isdigit() or (ch == "-" and self._peek(1).isdigit()):
                tokens.append(self._read_number())
                continue

            if ch.isalpha() or ch == "_":
                tokens.append(self._read_ident())
                continue

            raise PidlError(self.path, self.line, self.col, f"Unexpected character '{ch}'")

        tokens.append(Token("EOF", "", self.line, self.col))
        return tokens

    def _read_string(self) -> Token:
        start_line, start_col = self.line, self.col
        self._advance()  # opening quote
        out: List[str] = []
        escapes = {'"': '"', "\\": "\\", "n": "\n", "t": "\t", "r": "\r"}
        while self.pos < self.n:
            ch = self._advance()
            if ch == '"':
                return Token("STRING", "".join(out), start_line, start_col)
            if ch == "\n":
                raise PidlError(self.path, start_line, start_col, "Unterminated string literal")
            if ch == "\\":
                if self.pos >= self.n:
                    raise PidlError(self.path, start_line, start_col, "Unterminated escape sequence")
                esc = self._advance()
                if esc not in escapes:
                    raise PidlError(self.path, self.line, self.col, f"Invalid escape '\\{esc}'")
                out.append(escapes[esc])
            else:
                out.append(ch)
        raise PidlError(self.path, start_line, start_col, "Unterminated string literal")

    def _read_number(self) -> Token:
        start_line, start_col = self.line, self.col
        buf: List[str] = []
        if self._peek() == "-":
            buf.append(self._advance())
        is_float = False
        while self.pos < self.n and self._peek().isdigit():
            buf.append(self._advance())
        if self._peek() == "." and self._peek(1).isdigit():
            is_float = True
            buf.append(self._advance())
            while self.pos < self.n and self._peek().isdigit():
                buf.append(self._advance())
        if self._peek().isalpha() or self._peek() == "_":
            raise PidlError(self.path, self.line, self.col, "Invalid numeric literal suffix")
        return Token("FLOAT" if is_float else "INT", "".join(buf), start_line, start_col)

    def _read_ident(self) -> Token:
        start_line, start_col = self.line, self.col
        buf: List[str] = []
        while self.pos < self.n and (self._peek().isalnum() or self._peek() == "_"):
            buf.append(self._advance())
        return Token("IDENT", "".join(buf), start_line, start_col)


@dataclass
class TypeRef:
    kind: str  # prim, list, map, optional, named
    name: str = ""
    elem: Optional["TypeRef"] = None
    line: int = 1
    col: int = 1


@dataclass
class DefaultLit:
    kind: str  # bool, int, float, string, enum
    value: object
    enum_name: str = ""
    enum_item: str = ""
    line: int = 1
    col: int = 1


@dataclass
class FieldDecl:
    name: str
    type_ref: TypeRef
    default: Optional[DefaultLit]
    doc: str
    line: int
    col: int


@dataclass
class EnumItem:
    name: str
    value: int
    doc: str
    line: int
    col: int


@dataclass
class EnumDecl:
    name: str
    underlying: str
    items: List[EnumItem]
    doc: str
    line: int
    col: int


@dataclass
class StructDecl:
    name: str
    fields: List[FieldDecl]
    doc: str
    line: int
    col: int
    is_request: bool = False
    is_topic_filter: bool = False


@dataclass
class MethodDecl:
    name: str
    method_id: int
    struct_name: str
    inline_fields: Optional[List[FieldDecl]]  # None if reusing an existing struct
    reuse_struct: Optional[str]
    reply_type: str
    wire_name: str
    capability: Optional[str]  # "" for cap: none; None if omitted (error!)
    risk: str
    mode: str
    fd_mode: str
    doc: str
    line: int
    col: int


@dataclass
class TopicDecl:
    name: str
    topic_id: int
    filter_struct_name: str
    inline_fields: Optional[List[FieldDecl]]
    reuse_struct: Optional[str]
    event_type: str
    wire_name: str
    capability: Optional[str]
    doc: str
    line: int
    col: int


@dataclass
class ServiceDef:
    source_path: str
    name: str
    domain: Optional[str]
    cpp_namespace: Optional[str]
    doc: str
    line: int
    col: int
    enums: List[EnumDecl] = field(default_factory=list)
    structs: List[StructDecl] = field(default_factory=list)
    methods: List[MethodDecl] = field(default_factory=list)
    topics: List[TopicDecl] = field(default_factory=list)


class Parser:
    def __init__(self, path: str, tokens: Sequence[Token]):
        self.path = path
        self.tokens = tokens
        self.idx = 0

    def _cur(self) -> Token:
        return self.tokens[self.idx]

    def _peek(self, offset: int = 1) -> Token:
        pos = min(self.idx + offset, len(self.tokens) - 1)
        return self.tokens[pos]

    def _next(self) -> Token:
        tok = self.tokens[self.idx]
        if self.idx + 1 < len(self.tokens):
            self.idx += 1
        return tok

    def _err(self, tok: Token, msg: str) -> PidlError:
        return PidlError(self.path, tok.line, tok.col, msg)

    def _expect(self, kind: str, text: Optional[str] = None) -> Token:
        tok = self._cur()
        if tok.kind != kind or (text is not None and tok.text != text):
            want = f"'{text}'" if text is not None else kind
            got = tok.text if tok.text else tok.kind
            raise self._err(tok, f"Expected {want}, got '{got}'")
        return self._next()

    def _consume_docs(self) -> str:
        lines: List[str] = []
        while self._cur().kind == "DOC":
            lines.append(self._next().text)
        return " ".join(part for part in lines if part).strip()

    def _parse_qualified_name(self) -> Tuple[str, int, int]:
        first = self._expect("IDENT")
        parts = [first.text]
        while self._cur().kind == "SYM" and self._cur().text == ".":
            self._next()
            parts.append(self._expect("IDENT").text)
        return ".".join(parts), first.line, first.col

    def _parse_cpp_namespace(self) -> str:
        parts = [self._expect("IDENT").text]
        while self._cur().kind == "SYM" and self._cur().text == ":":
            self._expect("SYM", ":")
            self._expect("SYM", ":")
            parts.append(self._expect("IDENT").text)
        return "::".join(parts)

    def parse_file(self) -> ServiceDef:
        doc = self._consume_docs()
        svc_tok = self._expect("IDENT", "service")
        name, name_line, name_col = self._parse_qualified_name()
        svc = ServiceDef(self.path, name, None, None, doc, name_line, name_col)
        self._expect("SYM", "{")

        while not (self._cur().kind == "SYM" and self._cur().text == "}"):
            if self._cur().kind == "EOF":
                raise self._err(svc_tok, "Unexpected EOF inside service block")
            item_doc = self._consume_docs()
            if self._cur().kind == "SYM" and self._cur().text == "}":
                break
            tok = self._cur()
            if tok.kind != "IDENT":
                raise self._err(tok, f"Expected declaration in service block, got '{tok.text}'")
            if tok.text == "domain":
                self._next()
                if svc.domain is not None:
                    raise self._err(tok, "Duplicate 'domain' declaration")
                val = self._expect("IDENT")
                if val.text not in ("system", "app"):
                    raise self._err(val, "Expected 'system' or 'app' after 'domain'")
                svc.domain = val.text
                self._expect("SYM", ";")
            elif tok.text == "namespace":
                self._next()
                if svc.cpp_namespace is not None:
                    raise self._err(tok, "Duplicate 'namespace' declaration")
                svc.cpp_namespace = self._parse_cpp_namespace()
                self._expect("SYM", ";")
            elif tok.text == "enum":
                svc.enums.append(self._parse_enum(item_doc))
            elif tok.text == "struct":
                svc.structs.append(self._parse_struct(item_doc))
            elif tok.text == "method":
                svc.methods.append(self._parse_method(item_doc))
            elif tok.text == "topic":
                svc.topics.append(self._parse_topic(item_doc))
            else:
                raise self._err(tok, f"Unknown service declaration '{tok.text}'")

        self._expect("SYM", "}")
        trailing_doc = self._consume_docs()
        if trailing_doc:
            raise self._err(self._cur(), "Dangling doc comment at end of file")
        if self._cur().kind != "EOF":
            raise self._err(self._cur(), f"Unexpected trailing token '{self._cur().text}'")
        return svc

    def _parse_enum(self, doc: str) -> EnumDecl:
        self._expect("IDENT", "enum")
        name_tok = self._expect("IDENT")
        self._expect("SYM", ":")
        utype_tok = self._expect("IDENT")
        if utype_tok.text not in INT_BOUNDS:
            raise self._err(
                utype_tok,
                f"Invalid enum underlying type '{utype_tok.text}'; expected one of: {', '.join(INT_BOUNDS)}",
            )
        self._expect("SYM", "{")
        items: List[EnumItem] = []
        while not (self._cur().kind == "SYM" and self._cur().text == "}"):
            item_doc = self._consume_docs()
            if self._cur().kind == "SYM" and self._cur().text == "}":
                break
            item_tok = self._expect("IDENT")
            self._expect("SYM", "=")
            val_tok = self._expect("INT")
            items.append(EnumItem(item_tok.text, int(val_tok.text), item_doc, item_tok.line, item_tok.col))
            if self._cur().kind == "SYM" and self._cur().text == ",":
                self._next()
            elif not (self._cur().kind == "SYM" and self._cur().text == "}"):
                raise self._err(self._cur(), "Expected ',' or '}' after enum item")
        self._expect("SYM", "}")
        return EnumDecl(name_tok.text, utype_tok.text, items, doc, name_tok.line, name_tok.col)

    def _parse_struct(self, doc: str) -> StructDecl:
        self._expect("IDENT", "struct")
        name_tok = self._expect("IDENT")
        fields = self._parse_field_block()
        return StructDecl(name_tok.text, fields, doc, name_tok.line, name_tok.col)

    def _parse_field_block(self) -> List[FieldDecl]:
        self._expect("SYM", "{")
        fields: List[FieldDecl] = []
        while not (self._cur().kind == "SYM" and self._cur().text == "}"):
            fdoc = self._consume_docs()
            if self._cur().kind == "SYM" and self._cur().text == "}":
                break
            ftok = self._expect("IDENT")
            self._expect("SYM", ":")
            tref = self._parse_type_ref()
            default: Optional[DefaultLit] = None
            if self._cur().kind == "SYM" and self._cur().text == "=":
                self._next()
                default = self._parse_default_lit()
            self._expect("SYM", ";")
            fields.append(FieldDecl(ftok.text, tref, default, fdoc, ftok.line, ftok.col))
        self._expect("SYM", "}")
        return fields

    def _parse_type_ref(self) -> TypeRef:
        tok = self._expect("IDENT")
        if tok.text == "list":
            self._expect("SYM", "<")
            elem = self._parse_type_ref()
            self._expect("SYM", ">")
            return TypeRef("list", "list", elem, tok.line, tok.col)
        if tok.text == "optional":
            self._expect("SYM", "<")
            elem = self._parse_type_ref()
            self._expect("SYM", ">")
            return TypeRef("optional", "optional", elem, tok.line, tok.col)
        if tok.text == "map":
            self._expect("SYM", "<")
            key_tok = self._expect("IDENT")
            if key_tok.text != "string":
                raise self._err(key_tok, "map key type must be 'string'")
            self._expect("SYM", ",")
            elem = self._parse_type_ref()
            self._expect("SYM", ">")
            return TypeRef("map", "map", elem, tok.line, tok.col)
        if tok.text in PRIMITIVE_TYPES:
            return TypeRef("prim", tok.text, None, tok.line, tok.col)
        return TypeRef("named", tok.text, None, tok.line, tok.col)

    def _parse_default_lit(self) -> DefaultLit:
        tok = self._cur()
        if tok.kind == "IDENT" and tok.text in ("true", "false"):
            self._next()
            return DefaultLit("bool", tok.text == "true", line=tok.line, col=tok.col)
        if tok.kind == "INT":
            self._next()
            return DefaultLit("int", int(tok.text), line=tok.line, col=tok.col)
        if tok.kind == "FLOAT":
            self._next()
            return DefaultLit("float", float(tok.text), line=tok.line, col=tok.col)
        if tok.kind == "STRING":
            self._next()
            return DefaultLit("string", tok.text, line=tok.line, col=tok.col)
        if tok.kind == "IDENT" and self._peek().kind == "SYM" and self._peek().text == ".":
            enum_tok = self._next()
            self._expect("SYM", ".")
            item_tok = self._expect("IDENT")
            return DefaultLit(
                "enum",
                f"{enum_tok.text}.{item_tok.text}",
                enum_name=enum_tok.text,
                enum_item=item_tok.text,
                line=enum_tok.line,
                col=enum_tok.col,
            )
        raise self._err(tok, f"Invalid default literal '{tok.text}'")

    def _parse_req_spec(self) -> Tuple[Optional[List[FieldDecl]], Optional[str]]:
        tok = self._cur()
        if tok.kind == "SYM" and tok.text == "(":
            self._next()
            self._expect("SYM", ")")
            return [], None
        if tok.kind == "SYM" and tok.text == "{":
            return self._parse_field_block(), None
        if tok.kind == "IDENT":
            ref = self._next()
            return None, ref.text
        raise self._err(tok, "Expected '()', '{ ... }', or struct name for request/filter payload")

    def _parse_method(self, doc: str) -> MethodDecl:
        self._expect("IDENT", "method")
        name_tok = self._expect("IDENT")
        self._expect("SYM", "(")
        id_tok = self._expect("INT")
        self._expect("SYM", ")")

        struct_name = name_tok.text
        if self._cur().kind == "IDENT" and self._cur().text == "as":
            self._next()
            struct_name = self._expect("IDENT").text

        inline_fields, reuse_struct = self._parse_req_spec()
        self._expect("ARROW")
        reply_tok = self._expect("IDENT")

        self._expect("SYM", "{")
        seen: Set[str] = set()
        wire_name = ""
        cap: Optional[str] = None
        risk = "low"
        mode = "unary"
        fd_mode = "none"

        while not (self._cur().kind == "SYM" and self._cur().text == "}"):
            ktok = self._expect("IDENT")
            if ktok.text in seen:
                raise self._err(ktok, f"Duplicate method metadata key '{ktok.text}'")
            seen.add(ktok.text)
            self._expect("SYM", ":")
            if ktok.text == "wire":
                wire_name = self._expect("STRING").text
            elif ktok.text == "cap":
                if self._cur().kind == "IDENT" and self._cur().text == "none":
                    self._next()
                    cap = ""
                else:
                    cap = self._expect("STRING").text
            elif ktok.text == "risk":
                val = self._expect("IDENT")
                if val.text not in ("low", "medium", "high"):
                    raise self._err(val, "risk must be one of: low, medium, high")
                risk = val.text
            elif ktok.text == "mode":
                val = self._expect("IDENT")
                if val.text not in ("unary", "stream"):
                    raise self._err(val, "mode must be one of: unary, stream")
                mode = val.text
            elif ktok.text == "fd":
                val = self._expect("IDENT")
                if val.text not in ("none", "request", "reply", "both"):
                    raise self._err(val, "fd must be one of: none, request, reply, both")
                fd_mode = val.text
            else:
                raise self._err(ktok, f"Unknown method metadata key '{ktok.text}'")
            self._expect("SYM", ";")
        self._expect("SYM", "}")

        return MethodDecl(
            name=name_tok.text,
            method_id=int(id_tok.text),
            struct_name=struct_name,
            inline_fields=inline_fields,
            reuse_struct=reuse_struct,
            reply_type=reply_tok.text,
            wire_name=wire_name,
            capability=cap,
            risk=risk,
            mode=mode,
            fd_mode=fd_mode,
            doc=doc,
            line=name_tok.line,
            col=name_tok.col,
        )

    def _parse_topic(self, doc: str) -> TopicDecl:
        self._expect("IDENT", "topic")
        name_tok = self._expect("IDENT")
        self._expect("SYM", "(")
        id_tok = self._expect("INT")
        self._expect("SYM", ")")

        self._expect("IDENT", "as")
        filter_tok = self._expect("IDENT")
        inline_fields, reuse_struct = self._parse_req_spec()
        self._expect("ARROW")
        event_tok = self._expect("IDENT")

        self._expect("SYM", "{")
        seen: Set[str] = set()
        wire_name = ""
        cap: Optional[str] = None
        while not (self._cur().kind == "SYM" and self._cur().text == "}"):
            ktok = self._expect("IDENT")
            if ktok.text in seen:
                raise self._err(ktok, f"Duplicate topic metadata key '{ktok.text}'")
            seen.add(ktok.text)
            self._expect("SYM", ":")
            if ktok.text == "wire":
                wire_name = self._expect("STRING").text
            elif ktok.text == "cap":
                if self._cur().kind == "IDENT" and self._cur().text == "none":
                    self._next()
                    cap = ""
                else:
                    cap = self._expect("STRING").text
            else:
                raise self._err(ktok, f"Unknown topic metadata key '{ktok.text}'")
            self._expect("SYM", ";")
        self._expect("SYM", "}")

        return TopicDecl(
            name=name_tok.text,
            topic_id=int(id_tok.text),
            filter_struct_name=filter_tok.text,
            inline_fields=inline_fields,
            reuse_struct=reuse_struct,
            event_type=event_tok.text,
            wire_name=wire_name,
            capability=cap,
            doc=doc,
            line=name_tok.line,
            col=name_tok.col,
        )


def validate_service(svc: ServiceDef) -> None:
    p = svc.source_path
    if not svc.doc:
        raise PidlError(p, svc.line, svc.col, f"Service '{svc.name}' requires a '///' doc summary")
    if not SERVICE_NAME_RE.match(svc.name):
        raise PidlError(
            p, svc.line, svc.col,
            f"Invalid service name '{svc.name}'; expected lowercase dot-separated identifier (e.g. 'prism.system')",
        )
    if svc.domain is None:
        raise PidlError(p, svc.line, svc.col, f"Service '{svc.name}' missing mandatory 'domain system;' or 'domain app;'")
    if svc.domain == "system" and not svc.name.startswith("prism."):
        raise PidlError(p, svc.line, svc.col, f"System service '{svc.name}' must start with 'prism.'")
    if svc.domain == "app" and svc.name.startswith("prism."):
        raise PidlError(p, svc.line, svc.col, f"App service '{svc.name}' cannot use reserved 'prism.' prefix")
    if svc.cpp_namespace is not None and not CPP_NS_RE.match(svc.cpp_namespace):
        raise PidlError(p, svc.line, svc.col, f"Invalid C++ namespace '{svc.cpp_namespace}'")

    enums_by_name: Dict[str, EnumDecl] = {}
    structs_by_name: Dict[str, StructDecl] = {}
    type_names: Set[str] = set()

    for en in svc.enums:
        if en.name in type_names or en.name in ("Method", "Topic"):
            raise PidlError(p, en.line, en.col, f"Duplicate or reserved enum name '{en.name}'")
        if not en.items:
            raise PidlError(p, en.line, en.col, f"Enum '{en.name}' must declare at least one item")
        lo, hi, _ = INT_BOUNDS[en.underlying]
        seen_names: Set[str] = set()
        seen_vals: Set[int] = set()
        for item in en.items:
            if item.name in seen_names:
                raise PidlError(p, item.line, item.col, f"Duplicate enum item '{en.name}.{item.name}'")
            if item.value in seen_vals:
                raise PidlError(p, item.line, item.col, f"Duplicate enum value {item.value} in '{en.name}'")
            if not (lo <= item.value <= hi):
                raise PidlError(p, item.line, item.col, f"Enum value {item.value} out of range for '{en.underlying}'")
            seen_names.add(item.name)
            seen_vals.add(item.value)
        enums_by_name[en.name] = en
        type_names.add(en.name)

    for st in svc.structs:
        if st.name in type_names or st.name in ("Method", "Topic"):
            raise PidlError(p, st.line, st.col, f"Duplicate or reserved struct name '{st.name}'")
        structs_by_name[st.name] = st
        type_names.add(st.name)

    # Synthesize inline request/filter structs into type table for validation
    inline_structs: Dict[str, StructDecl] = {}
    for m in svc.methods:
        if m.inline_fields is not None:
            if m.struct_name in type_names or m.struct_name in ("Method", "Topic"):
                raise PidlError(p, m.line, m.col, f"Method request struct '{m.struct_name}' collides with existing type")
            sd = StructDecl(m.struct_name, m.inline_fields, m.doc, m.line, m.col, is_request=True)
            inline_structs[m.struct_name] = sd
            type_names.add(m.struct_name)
    for t in svc.topics:
        if t.inline_fields is not None:
            if t.filter_struct_name in type_names or t.filter_struct_name in ("Method", "Topic"):
                raise PidlError(p, t.line, t.col, f"Topic filter struct '{t.filter_struct_name}' collides with existing type")
            sd = StructDecl(t.filter_struct_name, t.inline_fields, t.doc, t.line, t.col, is_topic_filter=True)
            inline_structs[t.filter_struct_name] = sd
            type_names.add(t.filter_struct_name)

    all_struct_map: Dict[str, StructDecl] = {**structs_by_name, **inline_structs}

    def check_type_ref(tref: TypeRef) -> None:
        if tref.kind == "prim":
            return
        if tref.kind in ("list", "map", "optional"):
            assert tref.elem is not None
            check_type_ref(tref.elem)
            return
        if tref.name not in enums_by_name and tref.name not in all_struct_map:
            raise PidlError(p, tref.line, tref.col, f"Unknown type '{tref.name}'")

    def check_default(fld: FieldDecl) -> None:
        d = fld.default
        if d is None:
            return
        t = fld.type_ref
        if t.kind == "prim":
            if t.name == "bool":
                if d.kind != "bool":
                    raise PidlError(p, d.line, d.col, f"Field '{fld.name}' expects bool default")
            elif t.name in INT_BOUNDS:
                if d.kind != "int":
                    raise PidlError(p, d.line, d.col, f"Field '{fld.name}' expects integer default for '{t.name}'")
                lo, hi, _ = INT_BOUNDS[t.name]
                if not (lo <= int(d.value) <= hi):
                    raise PidlError(p, d.line, d.col, f"Default {d.value} out of range for '{t.name}'")
            elif t.name == "f64":
                if d.kind not in ("int", "float"):
                    raise PidlError(p, d.line, d.col, f"Field '{fld.name}' expects numeric default for 'f64'")
            elif t.name == "string":
                if d.kind != "string":
                    raise PidlError(p, d.line, d.col, f"Field '{fld.name}' expects string default")
        elif t.kind == "named" and t.name in enums_by_name:
            if d.kind != "enum" or d.enum_name != t.name:
                raise PidlError(p, d.line, d.col, f"Field '{fld.name}' expects enum default '{t.name}.<Item>'")
            en = enums_by_name[t.name]
            if not any(it.name == d.enum_item for it in en.items):
                raise PidlError(p, d.line, d.col, f"Unknown enum item '{d.enum_name}.{d.enum_item}'")
        else:
            raise PidlError(p, d.line, d.col, f"Default literal not supported on compound field '{fld.name}'")

    all_structs = list(structs_by_name.values()) + list(inline_structs.values())
    for st in all_structs:
        seen_fields: Set[str] = set()
        for fld in st.fields:
            if fld.name in seen_fields:
                raise PidlError(p, fld.line, fld.col, f"Duplicate field '{fld.name}' in struct '{st.name}'")
            if fld.name in CPP_RESERVED_KEYWORDS:
                raise PidlError(p, fld.line, fld.col, f"Field name '{fld.name}' is a reserved C++ keyword")
            seen_fields.add(fld.name)
            check_type_ref(fld.type_ref)
            check_default(fld)

    # Value-containment cycle detection
    visiting: Set[str] = set()
    visited: Set[str] = set()

    def check_cycle(st_name: str, origin: StructDecl) -> None:
        if st_name in visited:
            return
        if st_name in visiting:
            raise PidlError(p, origin.line, origin.col, f"Cyclic value containment involving struct '{st_name}'")
        visiting.add(st_name)
        st = all_struct_map[st_name]
        for fld in st.fields:
            if fld.type_ref.kind == "named" and fld.type_ref.name in all_struct_map:
                check_cycle(fld.type_ref.name, origin)
        visiting.remove(st_name)
        visited.add(st_name)

    for st in all_structs:
        check_cycle(st.name, st)

    # Validate methods
    seen_m_names: Set[str] = set()
    seen_m_ids: Set[int] = set()
    seen_wires: Set[str] = set()
    for m in svc.methods:
        if not m.doc:
            raise PidlError(p, m.line, m.col, f"Method '{m.name}' requires a '///' doc summary")
        if m.method_id <= 0:
            raise PidlError(p, m.line, m.col, f"Method '{m.name}' id must be >= 1")
        if m.name in seen_m_names:
            raise PidlError(p, m.line, m.col, f"Duplicate method name '{m.name}'")
        if m.method_id in seen_m_ids:
            raise PidlError(p, m.line, m.col, f"Duplicate method id {m.method_id}")
        if not m.wire_name:
            raise PidlError(p, m.line, m.col, f"Method '{m.name}' missing mandatory 'wire: \"...\";'")
        if m.wire_name in seen_wires:
            raise PidlError(p, m.line, m.col, f"Duplicate wire name '{m.wire_name}'")
        if m.capability is None:
            raise PidlError(p, m.line, m.col, f"Method '{m.name}' missing mandatory 'cap: \"...\";' (or 'cap: none;')")
        if m.reuse_struct is not None and m.reuse_struct not in structs_by_name:
            raise PidlError(p, m.line, m.col, f"Method '{m.name}' references unknown request struct '{m.reuse_struct}'")
        if m.reply_type not in structs_by_name:
            raise PidlError(p, m.line, m.col, f"Method '{m.name}' references unknown reply struct '{m.reply_type}'")
        seen_m_names.add(m.name)
        seen_m_ids.add(m.method_id)
        seen_wires.add(m.wire_name)

    # Validate topics
    seen_t_names: Set[str] = set()
    seen_t_ids: Set[int] = set()
    for t in svc.topics:
        if not t.doc:
            raise PidlError(p, t.line, t.col, f"Topic '{t.name}' requires a '///' doc summary")
        if t.topic_id <= 0:
            raise PidlError(p, t.line, t.col, f"Topic '{t.name}' id must be >= 1")
        if t.name in seen_t_names:
            raise PidlError(p, t.line, t.col, f"Duplicate topic name '{t.name}'")
        if t.topic_id in seen_t_ids:
            raise PidlError(p, t.line, t.col, f"Duplicate topic id {t.topic_id}")
        if not t.wire_name:
            raise PidlError(p, t.line, t.col, f"Topic '{t.name}' missing mandatory 'wire: \"...\";'")
        if t.wire_name in seen_wires:
            raise PidlError(p, t.line, t.col, f"Duplicate wire name '{t.wire_name}'")
        if t.capability is None:
            raise PidlError(p, t.line, t.col, f"Topic '{t.name}' missing mandatory 'cap: \"...\";' (or 'cap: none;')")
        if t.reuse_struct is not None and t.reuse_struct not in structs_by_name:
            raise PidlError(p, t.line, t.col, f"Topic '{t.name}' references unknown filter struct '{t.reuse_struct}'")
        if t.event_type not in structs_by_name:
            raise PidlError(p, t.line, t.col, f"Topic '{t.name}' references unknown event struct '{t.event_type}'")
        seen_t_names.add(t.name)
        seen_t_ids.add(t.topic_id)
        seen_wires.add(t.wire_name)


def validate_global(services: Sequence[ServiceDef]) -> None:
    by_name: Dict[str, ServiceDef] = {}
    by_hash: Dict[int, ServiceDef] = {}
    for svc in services:
        if svc.name in by_name:
            prev = by_name[svc.name]
            raise PidlError(
                svc.source_path, svc.line, svc.col,
                f"Duplicate service '{svc.name}' (already defined in {prev.source_path}:{prev.line})",
            )
        by_name[svc.name] = svc
        sid = fnv1a_32(svc.name)
        if sid in by_hash:
            prev = by_hash[sid]
            raise PidlError(
                svc.source_path, svc.line, svc.col,
                f"FNV-1a ServiceId collision ({sid}) between '{svc.name}' and '{prev.name}' ({prev.source_path})",
            )
        by_hash[sid] = svc


def topo_sort_structs(structs: Sequence[StructDecl]) -> List[StructDecl]:
    by_name = {s.name: s for s in structs}
    order: List[StructDecl] = []
    done: Set[str] = set()

    def collect_deps(tref: TypeRef, out: Set[str]) -> None:
        if tref.kind == "named" and tref.name in by_name:
            out.add(tref.name)
        elif tref.elem is not None:
            collect_deps(tref.elem, out)

    def visit(name: str) -> None:
        if name in done:
            return
        st = by_name[name]
        deps: Set[str] = set()
        for f in st.fields:
            collect_deps(f.type_ref, deps)
        for dep in sorted(deps):
            if dep != name:
                visit(dep)
        done.add(name)
        order.append(st)

    for s in structs:
        visit(s.name)
    return order


def cpp_type(tref: TypeRef) -> str:
    if tref.kind == "prim":
        return PRIMITIVE_TYPES[tref.name]
    if tref.kind == "list":
        assert tref.elem is not None
        return f"std::vector<{cpp_type(tref.elem)}>"
    if tref.kind == "map":
        assert tref.elem is not None
        return f"std::unordered_map<std::string, {cpp_type(tref.elem)}>"
    if tref.kind == "optional":
        assert tref.elem is not None
        return f"std::optional<{cpp_type(tref.elem)}>"
    return tref.name


def cpp_escape(text: str) -> str:
    return (
        text.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", "\\n")
        .replace("\r", "\\r")
        .replace("\t", "\\t")
    )


def cpp_default_initializer(fld: FieldDecl, enums_by_name: Dict[str, EnumDecl]) -> str:
    t = fld.type_ref
    d = fld.default
    if d is None:
        if t.kind == "prim":
            if t.name == "bool":
                return "{false}"
            if t.name == "f64":
                return "{0.0}"
            if t.name in INT_BOUNDS:
                return "{0}"
            return "{}"
        if t.kind == "named" and t.name in enums_by_name:
            first_item = enums_by_name[t.name].items[0].name
            return f"{{{t.name}::{first_item}}}"
        return "{}"

    if d.kind == "bool":
        return "{true}" if d.value else "{false}"
    if d.kind == "int":
        return f"{{{d.value}}}"
    if d.kind == "float":
        val = repr(d.value)
        return f"{{{val}}}"
    if d.kind == "string":
        return f'{{"{cpp_escape(str(d.value))}"}}'
    if d.kind == "enum":
        return f"{{{d.enum_name}::{d.enum_item}}}"
    return ""


def type_uses_headers(tref: TypeRef, headers: Set[str]) -> None:
    if tref.kind == "list":
        headers.add("<vector>")
    elif tref.kind == "map":
        headers.add("<unordered_map>")
    elif tref.kind == "optional":
        headers.add("<optional>")
    if tref.elem is not None:
        type_uses_headers(tref.elem, headers)


def emit_struct_codec(name: str, fields: Sequence[FieldDecl], lines: List[str]) -> None:
    if not fields:
        lines.append(f"inline void to_json(nlohmann::json &j, const {name} &)")
        lines.append("{")
        lines.append("    j = nlohmann::json::object();")
        lines.append("}")
        lines.append("")
        lines.append(f"inline void from_json(const nlohmann::json &, {name} &)")
        lines.append("{")
        lines.append("}")
        lines.append("")
        return

    has_optional = any(f.type_ref.kind == "optional" for f in fields)
    if not has_optional:
        fnames = ", ".join(f.name for f in fields)
        lines.append(f"NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT({name}, {fnames})")
        return

    lines.append(f"inline void to_json(nlohmann::json &j, const {name} &v)")
    lines.append("{")
    lines.append("    j = nlohmann::json::object();")
    for f in fields:
        if f.type_ref.kind == "optional":
            lines.append(f'    if (v.{f.name}.has_value()) {{ j["{f.name}"] = *v.{f.name}; }}')
        else:
            lines.append(f'    j["{f.name}"] = v.{f.name};')
    lines.append("}")
    lines.append("")
    lines.append(f"inline void from_json(const nlohmann::json &j, {name} &v)")
    lines.append("{")
    lines.append(f"    const {name} defaults{{}};")
    for f in fields:
        if f.type_ref.kind == "optional":
            assert f.type_ref.elem is not None
            lines.append(
                f'    if (j.contains("{f.name}") && !j.at("{f.name}").is_null()) '
                f'{{ v.{f.name} = j.at("{f.name}").get<{cpp_type(f.type_ref.elem)}>(); }} '
                f"else {{ v.{f.name}.reset(); }}"
            )
        else:
            lines.append(
                f'    v.{f.name} = j.contains("{f.name}") ? '
                f'j.at("{f.name}").get<{cpp_type(f.type_ref)}>() : defaults.{f.name};'
            )
    lines.append("}")
    lines.append("")


def resolve_cpp_namespace(svc: ServiceDef) -> str:
    if svc.cpp_namespace:
        return svc.cpp_namespace
    tail = svc.name.split(".")[-1]
    return f"prism::proto::{tail}"


def generate_dto_header(svc: ServiceDef) -> str:
    ns = resolve_cpp_namespace(svc)
    ns_tail = ns.split("::")[-1]
    enums_by_name = {e.name: e for e in svc.enums}
    method_by_struct: Dict[str, MethodDecl] = {}
    topic_by_struct: Dict[str, TopicDecl] = {}
    combined_structs: List[StructDecl] = list(svc.structs)
    for m in svc.methods:
        if m.inline_fields is not None:
            method_by_struct[m.struct_name] = m
            combined_structs.append(
                StructDecl(m.struct_name, m.inline_fields, m.doc, m.line, m.col, is_request=True)
            )
    for t in svc.topics:
        if t.inline_fields is not None:
            topic_by_struct[t.filter_struct_name] = t
            combined_structs.append(
                StructDecl(t.filter_struct_name, t.inline_fields, t.doc, t.line, t.col, is_topic_filter=True)
            )
    ordered_structs = topo_sort_structs(combined_structs)

    std_headers: Set[str] = {"<cstdint>", "<string>", "<string_view>"}
    for st in ordered_structs:
        for f in st.fields:
            type_uses_headers(f.type_ref, std_headers)

    lines: List[str] = [
        f"// Generated by tools/prism-proto-gen.py from {os.path.basename(svc.source_path)}. DO NOT EDIT.",
        "#pragma once",
        "",
        '#include "prism/protocols/common.hpp"',
        "",
    ]
    for h in sorted(std_headers):
        lines.append(f"#include {h}")
    lines.extend([
        "",
        f"namespace {ns} {{",
        "",
        f'inline constexpr std::string_view kServiceName = "{cpp_escape(svc.name)}";',
        "inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);",
        "",
    ])

    if svc.methods:
        lines.append("enum class Method : std::uint32_t {")
        for m in svc.methods:
            lines.append(f"    {m.name} = {m.method_id},")
        lines.append("};")
        lines.append("")

    if svc.topics:
        lines.append("enum class Topic : std::uint32_t {")
        for t in svc.topics:
            lines.append(f"    {t.name} = {t.topic_id},")
        lines.append("};")
        lines.append("")

    for en in svc.enums:
        _, _, ctype = INT_BOUNDS[en.underlying]
        lines.append(f"enum class {en.name} : {ctype} {{")
        for it in en.items:
            lines.append(f"    {it.name} = {it.value},")
        lines.append("};")
        lines.append("")

    for st in ordered_structs:
        lines.append(f"struct {st.name} {{")
        if st.name in method_by_struct:
            m = method_by_struct[st.name]
            lines.append(f"    static constexpr std::string_view kServiceName = {ns_tail}::kServiceName;")
            lines.append(f"    static constexpr svc::ServiceId kServiceId = {ns_tail}::kServiceId;")
            lines.append(f'    static constexpr std::string_view kMethodName = "{cpp_escape(m.wire_name)}";')
            lines.append(f"    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::{m.name});")
            lines.append(f"    using Reply = {m.reply_type};")
            if st.fields:
                lines.append("")
        elif st.name in topic_by_struct:
            t = topic_by_struct[st.name]
            lines.append(f"    static constexpr std::string_view kServiceName = {ns_tail}::kServiceName;")
            lines.append(f"    static constexpr svc::ServiceId kServiceId = {ns_tail}::kServiceId;")
            lines.append(f'    static constexpr std::string_view kTopicName = "{cpp_escape(t.wire_name)}";')
            lines.append(f"    static constexpr std::uint32_t kTopicId = static_cast<std::uint32_t>(Topic::{t.name});")
            lines.append(f"    using Event = {t.event_type};")
            if st.fields:
                lines.append("")
        for f in st.fields:
            init = cpp_default_initializer(f, enums_by_name)
            lines.append(f"    {cpp_type(f.type_ref)} {f.name}{init};")
        lines.append("};")
        lines.append("")

    for st in ordered_structs:
        emit_struct_codec(st.name, st.fields, lines)

    lines.append("")
    lines.append(f"}} // namespace {ns}")
    lines.append("")
    return "\n".join(lines)


def json_schema_for_type(
    tref: TypeRef,
    structs_by_name: Dict[str, StructDecl],
    enums_by_name: Dict[str, EnumDecl],
) -> dict:
    if tref.kind == "prim":
        if tref.name == "bool":
            return {"type": "boolean"}
        if tref.name == "string":
            return {"type": "string"}
        if tref.name == "f64":
            return {"type": "number"}
        return {"type": "integer", "format": tref.name}
    if tref.kind == "list":
        assert tref.elem is not None
        return {"type": "array", "items": json_schema_for_type(tref.elem, structs_by_name, enums_by_name)}
    if tref.kind == "map":
        assert tref.elem is not None
        return {
            "type": "object",
            "additionalProperties": json_schema_for_type(tref.elem, structs_by_name, enums_by_name),
        }
    if tref.kind == "optional":
        assert tref.elem is not None
        inner = json_schema_for_type(tref.elem, structs_by_name, enums_by_name)
        return {"oneOf": [inner, {"type": "null"}]}
    if tref.name in enums_by_name:
        en = enums_by_name[tref.name]
        return {"type": "integer", "enum": [it.value for it in en.items], "x-enumName": en.name}
    if tref.name in structs_by_name:
        return json_schema_for_fields(structs_by_name[tref.name].fields, structs_by_name, enums_by_name)
    return {"type": "object"}


def json_schema_for_fields(
    fields: Sequence[FieldDecl],
    structs_by_name: Dict[str, StructDecl],
    enums_by_name: Dict[str, EnumDecl],
) -> dict:
    props = {
        f.name: json_schema_for_type(f.type_ref, structs_by_name, enums_by_name)
        for f in fields
    }
    return {"type": "object", "properties": props}


def generate_descriptor_header(svc: ServiceDef, stem: str) -> str:
    ns = resolve_cpp_namespace(svc)
    structs_by_name: Dict[str, StructDecl] = {s.name: s for s in svc.structs}
    for m in svc.methods:
        if m.inline_fields is not None:
            structs_by_name[m.struct_name] = StructDecl(m.struct_name, m.inline_fields, m.doc, m.line, m.col)
    for t in svc.topics:
        if t.inline_fields is not None:
            structs_by_name[t.filter_struct_name] = StructDecl(t.filter_struct_name, t.inline_fields, t.doc, t.line, t.col)
    enums_by_name = {e.name: e for e in svc.enums}

    risk_map = {"low": "svc::RiskLevel::Low", "medium": "svc::RiskLevel::Medium", "high": "svc::RiskLevel::High"}
    mode_map = {"unary": "svc::CallMode::Unary", "stream": "svc::CallMode::ServerStream"}

    entries: List[str] = []
    for m in svc.methods:
        req_fields = m.inline_fields if m.inline_fields is not None else structs_by_name[m.reuse_struct].fields
        in_schema = json.dumps(
            json_schema_for_fields(req_fields, structs_by_name, enums_by_name), separators=(",", ":")
        )
        out_schema = json.dumps(
            json_schema_for_fields(structs_by_name[m.reply_type].fields, structs_by_name, enums_by_name),
            separators=(",", ":"),
        )
        cap_str = cpp_escape(m.capability or "")
        entries.append(
            "    {\n"
            f"        static_cast<std::uint32_t>(Method::{m.name}),\n"
            f'        "{cpp_escape(m.wire_name)}",\n'
            f'        "{cap_str}",\n'
            f"        {risk_map[m.risk]},\n"
            f"        {mode_map[m.mode]},\n"
            f'        "{cpp_escape(in_schema)}",\n'
            f'        "{cpp_escape(out_schema)}",\n'
            f'        "{cpp_escape(m.doc)}",\n'
            "    },"
        )

    for t in svc.topics:
        filt_fields = t.inline_fields if t.inline_fields is not None else structs_by_name[t.reuse_struct].fields
        in_schema = json.dumps(
            json_schema_for_fields(filt_fields, structs_by_name, enums_by_name), separators=(",", ":")
        )
        out_schema = json.dumps(
            json_schema_for_fields(structs_by_name[t.event_type].fields, structs_by_name, enums_by_name),
            separators=(",", ":"),
        )
        cap_str = cpp_escape(t.capability or "")
        entries.append(
            "    {\n"
            f"        static_cast<std::uint32_t>(Topic::{t.name}),\n"
            f'        "{cpp_escape(t.wire_name)}",\n'
            f'        "{cap_str}",\n'
            "        svc::RiskLevel::Low,\n"
            "        svc::CallMode::EventTopic,\n"
            f'        "{cpp_escape(in_schema)}",\n'
            f'        "{cpp_escape(out_schema)}",\n'
            f'        "{cpp_escape(t.doc)}",\n'
            "    },"
        )

    include_broker = svc.name != "prism.broker"
    lines: List[str] = [
        f"// Generated by tools/prism-proto-gen.py from {os.path.basename(svc.source_path)}. DO NOT EDIT.",
        "#pragma once",
        "",
        f'#include "prism/protocols/{stem}.hpp"',
    ]
    if include_broker:
        lines.append('#include "prism/protocols/broker.hpp"')
    lines.extend(
        [
            '#include "prism/svc/protocol.hpp"',
            "",
            "#include <array>",
            "#include <string>",
            "",
            f"namespace {ns} {{",
            "",
            f"inline constexpr std::array<svc::MethodDescriptor, {len(entries)}> kMethodDescriptors = {{{{",
            *entries,
            "}};",
            "",
            "inline constexpr svc::ServiceDescriptor MakeServiceDescriptor(bool implemented = true) noexcept",
            "{",
            f'    return {{kServiceId, kServiceName, "{cpp_escape(svc.doc)}", implemented, kMethodDescriptors}};',
            "}",
            "",
            "inline constexpr svc::ServiceDescriptor kServiceDescriptor = MakeServiceDescriptor(true);",
        ]
    )
    if include_broker:
        lines.extend(
            [
                "",
                "inline proto::broker::RegisterService BuildRegisterServiceRequest()",
                "{",
                "    proto::broker::RegisterService req;",
                "    req.name = std::string(kServiceName);",
                "    req.summary = std::string(kServiceDescriptor.summary);",
                "    req.methods.reserve(kMethodDescriptors.size());",
                "    for (const auto &method : kMethodDescriptors) {",
                "        req.methods.push_back({",
                "            method.method_id,",
                "            std::string(method.name),",
                "            std::string(method.capability),",
                "            std::string(svc::RiskLevelName(method.risk)),",
                "            std::string(svc::CallModeName(method.mode)),",
                "            std::string(method.input_schema),",
                "            std::string(method.output_schema),",
                "            std::string(method.summary),",
                "        });",
                "    }",
                "    return req;",
                "}",
            ]
        )
    lines.extend(["", f"}} // namespace {ns}", ""])
    return "\n".join(lines)


def write_if_changed(path: Path, content: str) -> bool:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists():
        try:
            if path.read_text(encoding="utf-8") == content:
                return False
        except OSError:
            pass
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(content, encoding="utf-8")
    os.replace(tmp, path)
    return True


def parse_idl_file(path: Path) -> ServiceDef:
    try:
        src = path.read_text(encoding="utf-8")
    except UnicodeDecodeError as exc:
        raise PidlError(str(path), 1, 1, f"File is not valid UTF-8: {exc}") from exc
    tokens = Lexer(str(path), src).tokenize()
    svc = Parser(str(path), tokens).parse_file()
    validate_service(svc)
    return svc


def main(argv: Sequence[str]) -> int:
    ap = argparse.ArgumentParser(description="Prism declarative .pidl protocol compiler")
    ap.add_argument("--idl", type=Path, help="Single .pidl input file")
    ap.add_argument("--idl-dir", type=Path, help="Directory containing *.pidl files")
    ap.add_argument("--inputs", nargs="*", type=Path, help="List of .pidl files")
    ap.add_argument("--out-dir", type=Path, help="Generated include root (writes prism/protocols/*.hpp)")
    ap.add_argument("--verify-global", action="store_true", help="Verify cross-service uniqueness and FNV-1a hashes")
    ap.add_argument("--check-only", action="store_true", help="Parse and validate only without writing headers")
    args = ap.parse_args(argv)

    idl_files: List[Path] = []
    if args.idl:
        idl_files.append(args.idl)
    if args.idl_dir:
        idl_files.extend(sorted(args.idl_dir.glob("*.pidl")))
    if args.inputs:
        idl_files.extend(args.inputs)

    if not idl_files:
        print("prism-proto-gen: no .pidl input files provided", file=sys.stderr)
        return 2
    if not args.check_only and not args.out_dir:
        print("prism-proto-gen: --out-dir is required unless --check-only is set", file=sys.stderr)
        return 2

    try:
        services: List[Tuple[Path, ServiceDef]] = []
        for path in idl_files:
            services.append((path, parse_idl_file(path)))
        if args.verify_global or len(services) > 1:
            validate_global([s for _, s in services])

        if args.check_only:
            return 0

        proto_out = args.out_dir / "prism" / "protocols"
        for path, svc in services:
            stem = path.stem
            write_if_changed(proto_out / f"{stem}.hpp", generate_dto_header(svc))
            write_if_changed(proto_out / f"{stem}_descriptor.hpp", generate_descriptor_header(svc, stem))
    except PidlError as err:
        print(str(err), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
