#include "prism/contracts/font.hpp"
#include "prism/protocols/fonts.hpp"
#include "prism/svc/service_module.hpp"

#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

struct FcPatternDeleter {
    void operator()(FcPattern *pat) const noexcept
    {
        if (pat) {
            FcPatternDestroy(pat);
        }
    }
};

struct FcFontSetDeleter {
    void operator()(FcFontSet *set) const noexcept
    {
        if (set) {
            FcFontSetDestroy(set);
        }
    }
};

struct FcObjectSetDeleter {
    void operator()(FcObjectSet *set) const noexcept
    {
        if (set) {
            FcObjectSetDestroy(set);
        }
    }
};

struct FcCharSetDeleter {
    void operator()(FcCharSet *set) const noexcept
    {
        if (set) {
            FcCharSetDestroy(set);
        }
    }
};

struct FcConfigDeleter {
    void operator()(FcConfig *cfg) const noexcept
    {
        if (cfg) {
            FcConfigDestroy(cfg);
        }
    }
};

using FcPatternPtr = std::unique_ptr<FcPattern, FcPatternDeleter>;
using FcFontSetPtr = std::unique_ptr<FcFontSet, FcFontSetDeleter>;
using FcObjectSetPtr = std::unique_ptr<FcObjectSet, FcObjectSetDeleter>;
using FcCharSetPtr = std::unique_ptr<FcCharSet, FcCharSetDeleter>;
using FcConfigPtr = std::unique_ptr<FcConfig, FcConfigDeleter>;

enum class LogicalFamily : std::uint8_t {
    Custom = 0,
    Sans,
    Serif,
    Mono,
    Cjk,
    Emoji,
};

LogicalFamily ParseLogicalFamily(std::string_view raw) noexcept
{
    if (raw.empty()) {
        return LogicalFamily::Sans;
    }

    std::string lower;
    lower.reserve(raw.size());
    for (const unsigned char ch : raw) {
        lower.push_back(static_cast<char>(std::tolower(ch)));
    }

    static constexpr std::array<std::pair<std::string_view, LogicalFamily>, 9> kAliases = {{
        {"sans", LogicalFamily::Sans},
        {"sans-serif", LogicalFamily::Sans},
        {"ui", LogicalFamily::Sans},
        {"system", LogicalFamily::Sans},
        {"serif", LogicalFamily::Serif},
        {"mono", LogicalFamily::Mono},
        {"monospace", LogicalFamily::Mono},
        {"cjk", LogicalFamily::Cjk},
        {"emoji", LogicalFamily::Emoji},
    }};

    for (const auto &[name, kind] : kAliases) {
        if (lower == name) {
            return kind;
        }
    }
    return LogicalFamily::Custom;
}

const char *FontconfigAliasFor(LogicalFamily family) noexcept
{
    switch (family) {
    case LogicalFamily::Sans:
        return "sans-serif";
    case LogicalFamily::Serif:
        return "serif";
    case LogicalFamily::Mono:
        return "monospace";
    case LogicalFamily::Cjk:
        return "sans-serif";
    case LogicalFamily::Emoji:
        return "emoji";
    case LogicalFamily::Custom:
        return "sans-serif";
    }
    return "sans-serif";
}

int CssWeightToFc(std::uint16_t css_weight) noexcept
{
    static constexpr std::array<std::pair<std::uint16_t, int>, 9> kMap = {{
        {150, FC_WEIGHT_THIN},
        {250, FC_WEIGHT_EXTRALIGHT},
        {350, FC_WEIGHT_LIGHT},
        {450, FC_WEIGHT_REGULAR},
        {550, FC_WEIGHT_MEDIUM},
        {650, FC_WEIGHT_SEMIBOLD},
        {750, FC_WEIGHT_BOLD},
        {850, FC_WEIGHT_EXTRABOLD},
        {1000, FC_WEIGHT_BLACK},
    }};
    for (const auto &[upper, fc] : kMap) {
        if (css_weight < upper) {
            return fc;
        }
    }
    return FC_WEIGHT_REGULAR;
}

std::uint16_t FcWeightToCss(int fc_weight) noexcept
{
    static constexpr std::array<std::pair<int, std::uint16_t>, 7> kMap = {{
        {FC_WEIGHT_THIN, 100},
        {FC_WEIGHT_LIGHT, 300},
        {FC_WEIGHT_REGULAR, 400},
        {FC_WEIGHT_MEDIUM, 500},
        {FC_WEIGHT_SEMIBOLD, 600},
        {FC_WEIGHT_BOLD, 700},
        {FC_WEIGHT_BLACK, 900},
    }};
    std::uint16_t best = 400;
    int best_dist = 10000;
    for (const auto &[fc, css] : kMap) {
        const int dist = std::abs(fc_weight - fc);
        if (dist < best_dist) {
            best_dist = dist;
            best = css;
        }
    }
    return best;
}

int SlantToFc(std::uint8_t slant) noexcept
{
    switch (static_cast<contracts::FontSlant>(slant)) {
    case contracts::FontSlant::Italic:
        return FC_SLANT_ITALIC;
    case contracts::FontSlant::Oblique:
        return FC_SLANT_OBLIQUE;
    case contracts::FontSlant::Normal:
    default:
        return FC_SLANT_ROMAN;
    }
}

std::uint8_t FcSlantToDto(int fc_slant) noexcept
{
    if (fc_slant == FC_SLANT_ITALIC) {
        return static_cast<std::uint8_t>(contracts::FontSlant::Italic);
    }
    if (fc_slant == FC_SLANT_OBLIQUE) {
        return static_cast<std::uint8_t>(contracts::FontSlant::Oblique);
    }
    return static_cast<std::uint8_t>(contracts::FontSlant::Normal);
}

bool IsSystemFontPath(const std::filesystem::path &path) noexcept
{
    const std::string text = path.lexically_normal().string();
    return text.starts_with("/usr/share/fonts/") || text.starts_with("/usr/local/share/fonts/");
}

std::string PatternString(FcPattern *pattern, const char *prop)
{
    FcChar8 *raw = nullptr;
    if (FcPatternGetString(pattern, prop, 0, &raw) == FcResultMatch && raw) {
        return reinterpret_cast<const char *>(raw);
    }
    return {};
}

bool PatternSupportsCjk(FcPattern *pattern) noexcept
{
    FcCharSet *cs = nullptr;
    if (FcPatternGetCharSet(pattern, FC_CHARSET, 0, &cs) != FcResultMatch || !cs) {
        return false;
    }
    return FcCharSetHasChar(cs, 0x4E2DU) == FcTrue; // '中'
}

constexpr std::array<MethodDescriptor, 5> kFontsMethods = {{
    {static_cast<std::uint32_t>(proto::fonts::Method::GetDefaults), "fonts.get_defaults", "",
     RiskLevel::Low, CallMode::Unary, "{}",
     "{\"ui_family\":\"string\",\"mono_family\":\"string\",\"serif_family\":\"string\","
     "\"fallback_families\":[\"string\"],\"scale\":\"number\",\"generation\":\"uint64\"}",
     "Query OS default font families, fallback chain, and global text scale"},
    {static_cast<std::uint32_t>(proto::fonts::Method::ListFamilies), "fonts.list_families", "",
     RiskLevel::Low, CallMode::Unary, "{}",
     "{\"families\":[{\"family\":\"string\",\"weights\":[\"uint16\"],\"has_italic\":\"bool\","
     "\"monospace\":\"bool\",\"cjk\":\"bool\"}],\"generation\":\"uint64\"}",
     "List installed system and user font families"},
    {static_cast<std::uint32_t>(proto::fonts::Method::Resolve), "fonts.resolve", "", RiskLevel::Low,
     CallMode::Unary,
     "{\"family\":\"string\",\"weight\":\"uint16\",\"slant\":\"uint8\",\"codepoint\":\"uint32\"}",
     "{\"matched_family\":\"string\",\"path\":\"string\",\"face_index\":\"int\","
     "\"weight\":\"uint16\",\"slant\":\"uint8\",\"monospace\":\"bool\",\"user_owned\":\"bool\"}",
     "Resolve a font face by family/weight/slant/codepoint; user fonts include a read-only FD"},
    {static_cast<std::uint32_t>(proto::fonts::Method::Refresh), "fonts.refresh", "", RiskLevel::Low,
     CallMode::Unary, "{}", "{\"generation\":\"uint64\",\"family_count\":\"uint32\"}",
     "Rescan system and user font directories and broadcast fonts.changed"},
    {static_cast<std::uint32_t>(proto::fonts::Topic::Changed), "fonts.changed", "", RiskLevel::Low,
     CallMode::EventTopic, "{}",
     "{\"generation\":\"uint64\",\"ui_family\":\"string\",\"mono_family\":\"string\","
     "\"serif_family\":\"string\",\"scale\":\"number\"}",
     "Subscribe to OS font defaults and directory updates"},
}};

class FontsService final : public IServiceModule {
public:
    FontsService()
    {
        ReloadCatalogLocked();
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {proto::fonts::kServiceId, proto::fonts::kServiceName,
                "OS font catalog, fallback resolution, and sandboxed user font grants", true,
                kFontsMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::fonts::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 4> kHandlers = {{
            {Method::GetDefaults, &FontsService::HandleGetDefaults},
            {Method::ListFamilies, &FontsService::HandleListFamilies},
            {Method::Resolve, &FontsService::HandleResolve},
            {Method::Refresh, &FontsService::HandleRefresh},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown fonts method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        if (ctx.topic_id != static_cast<std::uint32_t>(proto::fonts::Topic::Changed)) {
            return Status::NotFound;
        }
        std::lock_guard<std::mutex> lock(mu_);
        subscribers_.push_back({ctx.client_id, ctx.sub_id, ctx.responder});
        return Status::Ok;
    }

    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override
    {
        std::lock_guard<std::mutex> lock(mu_);
        std::erase_if(subscribers_, [client_id, sub_id](const Subscriber &sub) {
            return sub.client_id == client_id && sub.sub_id == sub_id;
        });
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        std::lock_guard<std::mutex> lock(mu_);
        std::erase_if(subscribers_,
                      [client_id](const Subscriber &sub) { return sub.client_id == client_id; });
    }

private:
    using MethodHandler = void (FontsService::*)(const ServiceCallContext &);

    struct Subscriber {
        ClientId client_id{0};
        std::uint64_t sub_id{0};
        ServiceResponder *responder{nullptr};
    };

    struct CatalogSnapshot {
        FcConfigPtr config;
        proto::fonts::DefaultsReply defaults;
        std::vector<proto::fonts::FamilyInfo> families;
    };

    static CatalogSnapshot BuildCatalogSnapshot(std::uint64_t generation)
    {
        CatalogSnapshot snap;
        snap.config.reset(FcInitLoadConfigAndFonts());
        snap.defaults.generation = generation;
        snap.defaults.scale = 1.0;

        if (!snap.config) {
            return snap;
        }

        snap.defaults.ui_family = MatchFamilyName(snap.config.get(), "sans-serif", 0U);
        snap.defaults.mono_family = MatchFamilyName(snap.config.get(), "monospace", 0U);
        snap.defaults.serif_family = MatchFamilyName(snap.config.get(), "serif", 0U);
        snap.defaults.fallback_families = BuildFallbackChain(snap.config.get());
        snap.families = ScanFamilies(snap.config.get());
        return snap;
    }

    void ReloadCatalogLocked()
    {
        CatalogSnapshot snap = BuildCatalogSnapshot(generation_);
        config_ = std::move(snap.config);
        defaults_ = std::move(snap.defaults);
        families_ = std::move(snap.families);
    }

    static std::string MatchFamilyName(FcConfig *cfg, const char *alias, std::uint32_t codepoint)
    {
        if (!cfg) {
            return {};
        }

        FcPatternPtr pat(FcPatternCreate());
        if (!pat) {
            return {};
        }
        FcPatternAddString(pat.get(), FC_FAMILY, reinterpret_cast<const FcChar8 *>(alias));
        if (codepoint != 0U) {
            FcCharSetPtr cs(FcCharSetCreate());
            if (cs) {
                FcCharSetAddChar(cs.get(), codepoint);
                FcPatternAddCharSet(pat.get(), FC_CHARSET, cs.get());
            }
        }
        FcConfigSubstitute(cfg, pat.get(), FcMatchPattern);
        FcDefaultSubstitute(pat.get());

        FcResult result = FcResultNoMatch;
        FcPatternPtr matched(FcFontMatch(cfg, pat.get(), &result));
        if (!matched) {
            return {};
        }
        return PatternString(matched.get(), FC_FAMILY);
    }

    static std::vector<std::string> BuildFallbackChain(FcConfig *cfg)
    {
        std::vector<std::string> chain;
        if (!cfg) {
            return chain;
        }

        FcPatternPtr pat(FcPatternCreate());
        if (!pat) {
            return chain;
        }
        FcPatternAddString(pat.get(), FC_FAMILY, reinterpret_cast<const FcChar8 *>("sans-serif"));
        FcConfigSubstitute(cfg, pat.get(), FcMatchPattern);
        FcDefaultSubstitute(pat.get());

        FcResult result = FcResultNoMatch;
        FcFontSetPtr sorted(FcFontSort(cfg, pat.get(), FcTrue, nullptr, &result));
        if (!sorted) {
            return chain;
        }

        std::set<std::string> seen;
        constexpr std::size_t kMaxFallbackFamilies = 16U;
        for (int i = 0; i < sorted->nfont && chain.size() < kMaxFallbackFamilies; ++i) {
            std::string fam = PatternString(sorted->fonts[i], FC_FAMILY);
            if (!fam.empty() && seen.insert(fam).second) {
                chain.push_back(std::move(fam));
            }
        }
        return chain;
    }

    static std::vector<proto::fonts::FamilyInfo> ScanFamilies(FcConfig *cfg)
    {
        std::vector<proto::fonts::FamilyInfo> out;
        if (!cfg) {
            return out;
        }

        FcPatternPtr pat(FcPatternCreate());
        FcObjectSetPtr os(FcObjectSetBuild(FC_FAMILY, FC_WEIGHT, FC_SLANT, FC_SPACING, FC_CHARSET,
                                           static_cast<const char *>(nullptr)));
        if (!pat || !os) {
            return out;
        }

        FcFontSetPtr set(FcFontList(cfg, pat.get(), os.get()));
        if (!set) {
            return out;
        }

        struct Accum {
            std::set<std::uint16_t> weights;
            bool has_italic{false};
            bool monospace{false};
            bool cjk{false};
        };

        std::map<std::string, Accum> by_family;
        for (int i = 0; i < set->nfont; ++i) {
            FcPattern *font = set->fonts[i];
            const std::string name = PatternString(font, FC_FAMILY);
            if (name.empty()) {
                continue;
            }
            auto &acc = by_family[name];

            int fc_weight = FC_WEIGHT_REGULAR;
            if (FcPatternGetInteger(font, FC_WEIGHT, 0, &fc_weight) == FcResultMatch) {
                acc.weights.insert(FcWeightToCss(fc_weight));
            } else {
                acc.weights.insert(400U);
            }

            int fc_slant = FC_SLANT_ROMAN;
            if (FcPatternGetInteger(font, FC_SLANT, 0, &fc_slant) == FcResultMatch &&
                fc_slant != FC_SLANT_ROMAN) {
                acc.has_italic = true;
            }

            int spacing = FC_PROPORTIONAL;
            if (FcPatternGetInteger(font, FC_SPACING, 0, &spacing) == FcResultMatch &&
                (spacing == FC_MONO || spacing == FC_CHARCELL)) {
                acc.monospace = true;
            }

            if (!acc.cjk && PatternSupportsCjk(font)) {
                acc.cjk = true;
            }
        }

        out.reserve(by_family.size());
        for (auto &[name, acc] : by_family) {
            proto::fonts::FamilyInfo info;
            info.family = name;
            info.weights.assign(acc.weights.begin(), acc.weights.end());
            info.has_italic = acc.has_italic;
            info.monospace = acc.monospace;
            info.cjk = acc.cjk;
            out.push_back(std::move(info));
        }
        return out;
    }

    bool ResolveFontLocked(const proto::fonts::Resolve &req, proto::fonts::ResolveReply &out) const
    {
        if (!config_) {
            return false;
        }

        FcPatternPtr pat(FcPatternCreate());
        if (!pat) {
            return false;
        }

        const LogicalFamily logical = ParseLogicalFamily(req.family);
        const char *query_family =
            logical == LogicalFamily::Custom ? req.family.c_str() : FontconfigAliasFor(logical);
        FcPatternAddString(pat.get(), FC_FAMILY, reinterpret_cast<const FcChar8 *>(query_family));
        FcPatternAddInteger(pat.get(), FC_WEIGHT, CssWeightToFc(req.weight));
        FcPatternAddInteger(pat.get(), FC_SLANT, SlantToFc(req.slant));

        if (req.codepoint != 0U) {
            FcCharSetPtr cs(FcCharSetCreate());
            if (cs) {
                FcCharSetAddChar(cs.get(), req.codepoint);
                FcPatternAddCharSet(pat.get(), FC_CHARSET, cs.get());
            }
        } else if (logical == LogicalFamily::Cjk) {
            FcCharSetPtr cs(FcCharSetCreate());
            if (cs) {
                FcCharSetAddChar(cs.get(), 0x4E2DU);
                FcPatternAddCharSet(pat.get(), FC_CHARSET, cs.get());
            }
        }

        FcConfigSubstitute(config_.get(), pat.get(), FcMatchPattern);
        FcDefaultSubstitute(pat.get());

        FcResult result = FcResultNoMatch;
        FcPatternPtr matched(FcFontMatch(config_.get(), pat.get(), &result));
        if (!matched) {
            return false;
        }

        out.matched_family = PatternString(matched.get(), FC_FAMILY);
        out.path = PatternString(matched.get(), FC_FILE);
        if (out.path.empty()) {
            return false;
        }

        int index = 0;
        if (FcPatternGetInteger(matched.get(), FC_INDEX, 0, &index) == FcResultMatch) {
            out.face_index = index;
        }

        int fc_weight = FC_WEIGHT_REGULAR;
        if (FcPatternGetInteger(matched.get(), FC_WEIGHT, 0, &fc_weight) == FcResultMatch) {
            out.weight = FcWeightToCss(fc_weight);
        }

        int fc_slant = FC_SLANT_ROMAN;
        if (FcPatternGetInteger(matched.get(), FC_SLANT, 0, &fc_slant) == FcResultMatch) {
            out.slant = FcSlantToDto(fc_slant);
        }

        int spacing = FC_PROPORTIONAL;
        if (FcPatternGetInteger(matched.get(), FC_SPACING, 0, &spacing) == FcResultMatch) {
            out.monospace = (spacing == FC_MONO || spacing == FC_CHARCELL);
        }

        out.user_owned = !IsSystemFontPath(out.path);
        return true;
    }

    void HandleGetDefaults(const ServiceCallContext &ctx)
    {
        proto::fonts::DefaultsReply reply;
        {
            std::lock_guard<std::mutex> lock(mu_);
            reply = defaults_;
        }
        ctx.ReplyDto(reply);
    }

    void HandleListFamilies(const ServiceCallContext &ctx)
    {
        proto::fonts::ListFamiliesReply reply;
        {
            std::lock_guard<std::mutex> lock(mu_);
            reply.families = families_;
            reply.generation = generation_;
        }
        ctx.ReplyDto(reply);
    }

    void HandleResolve(const ServiceCallContext &ctx)
    {
        proto::fonts::Resolve req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid fonts.resolve payload");
            return;
        }

        proto::fonts::ResolveReply reply;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!ResolveFontLocked(req, reply)) {
                ctx.ReplyError(Status::NotFound, "No matching font face found");
                return;
            }
        }

        ScopedFd user_fd;
        if (reply.user_owned) {
            user_fd = ScopedFd(::open(reply.path.c_str(), O_RDONLY | O_CLOEXEC));
            if (!user_fd) {
                ctx.ReplyError(Status::PermissionDenied, "Failed to open user font read-only");
                return;
            }
        }
        ctx.ReplyDto(reply, user_fd ? user_fd.Get() : -1);
    }

    void HandleRefresh(const ServiceCallContext &ctx)
    {
        // Build the new Fontconfig snapshot outside mu_ so concurrent queries are never stalled.
        CatalogSnapshot snap = BuildCatalogSnapshot(0U);

        proto::fonts::RefreshReply reply;
        proto::fonts::ChangedEvent event;
        std::vector<Subscriber> targets;
        {
            std::lock_guard<std::mutex> lock(mu_);
            ++generation_;
            snap.defaults.generation = generation_;
            config_ = std::move(snap.config);
            defaults_ = std::move(snap.defaults);
            families_ = std::move(snap.families);
            reply.generation = generation_;
            reply.family_count = static_cast<std::uint32_t>(families_.size());
            event.generation = generation_;
            event.ui_family = defaults_.ui_family;
            event.mono_family = defaults_.mono_family;
            event.serif_family = defaults_.serif_family;
            event.scale = defaults_.scale;
            targets = subscribers_;
        }

        ctx.ReplyDto(reply);

        const auto encoded = proto::EncodeDto(event);
        for (const auto &sub : targets) {
            if (sub.responder) {
                sub.responder->EmitEvent(sub.client_id, sub.sub_id, proto::fonts::kServiceId,
                                         static_cast<std::uint32_t>(proto::fonts::Topic::Changed),
                                         encoded);
            }
        }
    }

    mutable std::mutex mu_;
    FcConfigPtr config_;
    std::uint64_t generation_{1};
    proto::fonts::DefaultsReply defaults_;
    std::vector<proto::fonts::FamilyInfo> families_;
    std::vector<Subscriber> subscribers_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateFontsService()
{
    return std::make_unique<FontsService>();
}

} // namespace prism::svc
