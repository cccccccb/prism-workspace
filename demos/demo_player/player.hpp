#pragma once

#include "catalogue.hpp"
#include "player_contract.hpp"

#include "prism/app/backend_sdk.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace prism::music {

class Player {
public:
    Player(const PrismHostApiV1 *host, std::string_view assets_root);

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args);
    void Tick(std::uint64_t now_ns);
    void Complete(const PrismWorkCompletionV1 &completion);
    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);

private:
    using ActionHandler = void (Player::*)(std::span<const PrismValueV1>);

    void HandleTogglePlay(std::span<const PrismValueV1>);
    void HandlePrevTrack(std::span<const PrismValueV1>);
    void HandleNextTrack(std::span<const PrismValueV1>);
    void HandleToggleRepeat(std::span<const PrismValueV1>);
    void HandleToggleFavorite(std::span<const PrismValueV1>);
    void HandleToggleLibrary(std::span<const PrismValueV1>);
    void HandleToggleVideoMode(std::span<const PrismValueV1>);
    void HandlePreviewSeek(std::span<const PrismValueV1> args);
    void HandleCommitSeek(std::span<const PrismValueV1> args);
    void HandleSetVolume(std::span<const PrismValueV1> args);
    void HandleSelectTrack(std::span<const PrismValueV1> args);

    bool LoadCatalogue();
    void Publish();
    void ScheduleTick();
    static std::string FormatTime(std::uint32_t seconds);

    const PrismHostApiV1 *host_{nullptr};
    std::string assets_root_;
    prism::player::Contract::Writer writer_;
    prism::app::ServiceClient services_;
    prism::app::AudioClient audio_svc_;
    prism::app::MediaClient media_svc_;
    prism::app::CallGuard audio_call_;
    prism::app::CallGuard media_call_;
    Catalogue catalogue_;
    std::size_t track_{0};
    bool pending_{false};
    bool playing_{false};
    bool library_{false};
    bool video_mode_{false};
    bool repeat_{false};
    bool catalogue_valid_{false};
    double progress_{0.0};
    double volume_{0.8};
    std::string status_;
};

} // namespace prism::music
