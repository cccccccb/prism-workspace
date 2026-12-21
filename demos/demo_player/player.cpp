#include "player.hpp"

#include "prism/app/module_support.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace prism::music {

namespace {

constexpr std::uint64_t kCatalogReserveBytes = 1024ULL * 1024ULL;
constexpr std::uint64_t kCatalogMaxResultBytes = 512ULL * 1024ULL;
constexpr std::uint64_t kPlaybackTickNs = 250000000ULL; // 4 Hz UI progress updates

} // namespace

Player::Player(const PrismHostApiV1 *host, std::string_view assets_root)
    : host_(host), assets_root_(assets_root), writer_(host), bus_(host)
{
    LoadCatalogue();
    Publish();
    ScheduleTick();
}

void Player::OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
{
    using prism::player::LocalAction;
    static constexpr std::array<std::pair<LocalAction, ActionHandler>, 11> kHandlers = {{
        {LocalAction::TogglePlay, &Player::HandleTogglePlay},
        {LocalAction::PrevTrack, &Player::HandlePrevTrack},
        {LocalAction::NextTrack, &Player::HandleNextTrack},
        {LocalAction::ToggleRepeat, &Player::HandleToggleRepeat},
        {LocalAction::ToggleFavorite, &Player::HandleToggleFavorite},
        {LocalAction::ToggleLibrary, &Player::HandleToggleLibrary},
        {LocalAction::ToggleVideoMode, &Player::HandleToggleVideoMode},
        {LocalAction::PreviewSeek, &Player::HandlePreviewSeek},
        {LocalAction::CommitSeek, &Player::HandleCommitSeek},
        {LocalAction::SetVolume, &Player::HandleSetVolume},
        {LocalAction::SelectTrack, &Player::HandleSelectTrack},
    }};

    const auto action = static_cast<LocalAction>(action_id);
    for (const auto &[key, handler] : kHandlers) {
        if (key == action) {
            (this->*handler)(args);
            return;
        }
    }
}

void Player::Tick(std::uint64_t)
{
    if (playing_ && catalogue_valid_ && !catalogue_.tracks.empty()) {
        const auto duration =
            std::max<std::uint32_t>(1, catalogue_.tracks[track_].duration_seconds);
        progress_ += 0.25 / static_cast<double>(duration);
        if (progress_ >= 1.0) {
            if (repeat_) {
                progress_ = 0.0;
            } else {
                track_ = (track_ + 1) % catalogue_.tracks.size();
                progress_ = 0.0;
            }
        }
        Publish();
    }

    ScheduleTick();
}

void Player::Complete(const PrismWorkCompletionV1 &completion)
{
    if (completion.task_id != CatalogueTaskId) {
        return;
    }

    pending_ = false;
    if (completion.status == PRISM_WORK_SUCCEEDED_V1 && completion.result.data &&
        completion.result.size > 0) {
        const std::string_view bytes(reinterpret_cast<const char *>(completion.result.data),
                                     completion.result.size);
        const auto decoded = DecodeCatalogueResult(bytes);
        if (decoded.ok && !decoded.catalogue.tracks.empty()) {
            catalogue_ = decoded.catalogue;
            catalogue_valid_ = true;
            track_ = 0;
            status_.clear();
        } else {
            status_ = decoded.error.empty() ? "Invalid catalog" : decoded.error;
        }
    }

    Publish();
}

void Player::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    bus_.OnServiceReply(reply);
}

void Player::OnServiceEvent(const PrismServiceEventV1 &event)
{
    bus_.OnServiceEvent(event);
}

void Player::HandleTogglePlay(std::span<const PrismValueV1>)
{
    playing_ = !playing_;
    Publish();
}

void Player::HandlePrevTrack(std::span<const PrismValueV1>)
{
    if (!catalogue_valid_ || catalogue_.tracks.empty()) {
        return;
    }

    track_ = (track_ + catalogue_.tracks.size() - 1) % catalogue_.tracks.size();
    progress_ = 0.0;
    Publish();
}

void Player::HandleNextTrack(std::span<const PrismValueV1>)
{
    if (!catalogue_valid_ || catalogue_.tracks.empty()) {
        return;
    }

    track_ = (track_ + 1) % catalogue_.tracks.size();
    progress_ = 0.0;
    Publish();
}

void Player::HandleToggleRepeat(std::span<const PrismValueV1>)
{
    repeat_ = !repeat_;
    Publish();
}

void Player::HandleToggleFavorite(std::span<const PrismValueV1>)
{
    if (!catalogue_valid_ || track_ >= catalogue_.tracks.size()) {
        return;
    }

    catalogue_.tracks[track_].favorite = !catalogue_.tracks[track_].favorite;
    Publish();
}

void Player::HandleToggleLibrary(std::span<const PrismValueV1>)
{
    library_ = !library_;
    if (library_) {
        video_mode_ = false;
    }
    Publish();
}

void Player::HandleToggleVideoMode(std::span<const PrismValueV1>)
{
    video_mode_ = !video_mode_;
    if (video_mode_) {
        library_ = false;
        if (bus_.Available()) {
            media_call_ = bus_.Send(
                prism::proto::media::Open{
                    .source_uri = "prism://demo/sample",
                    .use_attached_fd = false,
                    .hardware_decode = true,
                },
                {});
        }
    }
    Publish();
}

void Player::HandlePreviewSeek(std::span<const PrismValueV1> args)
{
    prism::player::PreviewSeekPayload payload{};
    if (!prism::player::Contract::Decoder::DecodePreviewSeek(args, payload)) {
        return;
    }

    progress_ = std::clamp(payload.pos, 0.0, 1.0);
    Publish();
}

void Player::HandleCommitSeek(std::span<const PrismValueV1> args)
{
    prism::player::CommitSeekPayload payload{};
    if (!prism::player::Contract::Decoder::DecodeCommitSeek(args, payload)) {
        return;
    }

    progress_ = std::clamp(payload.pos, 0.0, 1.0);
    Publish();
}

void Player::HandleSetVolume(std::span<const PrismValueV1> args)
{
    prism::player::SetVolumePayload payload{};
    if (!prism::player::Contract::Decoder::DecodeSetVolume(args, payload)) {
        return;
    }

    volume_ = std::clamp(payload.vol, 0.0, 1.0);
    if (bus_.Available()) {
        audio_call_ = bus_.Send(prism::proto::audio::SetVolume{.volume = volume_}, {});
    }
    Publish();
}

void Player::HandleSelectTrack(std::span<const PrismValueV1> args)
{
    prism::player::SelectTrackPayload payload{};
    if (!prism::player::Contract::Decoder::DecodeSelectTrack(args, payload)) {
        return;
    }

    const auto idx = static_cast<std::size_t>(payload.id);
    if (catalogue_valid_ && idx < catalogue_.tracks.size()) {
        track_ = idx;
        progress_ = 0.0;
        playing_ = true;
        library_ = false;
        Publish();
    }
}

bool Player::LoadCatalogue()
{
    if (!host_ || !host_->submit_work || assets_root_.empty()) {
        return false;
    }

    const std::string request_json = nlohmann::json(CatalogueRequest{assets_root_}).dump();

    PrismWorkRequestV1 req{};
    req.struct_size = sizeof(req);
    req.task_id = CatalogueTaskId;
    req.priority = PRISM_WORK_CRITICAL_V1;
    req.reserve_bytes = kCatalogReserveBytes;
    req.max_result_bytes = kCatalogMaxResultBytes;
    req.input = {reinterpret_cast<const std::uint8_t *>(request_json.data()), request_json.size()};
    req.work = &PrepareCatalogue;

    pending_ = (host_->submit_work(host_->context, &req) == PRISM_WORK_ACCEPTED_V1);
    return pending_;
}

void Player::ScheduleTick()
{
    prism::app::Tick(host_, kPlaybackTickNs);
}

std::string Player::FormatTime(std::uint32_t seconds)
{
    const std::uint32_t mins = seconds / 60;
    const std::uint32_t secs = seconds % 60;
    return std::to_string(mins) + ":" + (secs < 10 ? "0" : "") + std::to_string(secs);
}

void Player::Publish()
{
    std::string title = "Prism Media";
    std::string artist = pending_ ? "Loading library…" : "Ready";
    std::string cover = "cover_1.png";
    std::uint32_t duration_sec = 210;
    bool fav = false;

    std::vector<std::string> owned_durations;
    std::vector<prism::player::TrackItem> items;

    if (catalogue_valid_ && !catalogue_.tracks.empty()) {
        const auto &cur = catalogue_.tracks[track_];
        title = cur.title;
        artist = cur.artist;
        cover = "cover_" + std::to_string((track_ % 3) + 1) + ".png";
        duration_sec = cur.duration_seconds;
        fav = cur.favorite;

        owned_durations.reserve(catalogue_.tracks.size());
        items.reserve(catalogue_.tracks.size());
        for (std::size_t i = 0; i < catalogue_.tracks.size(); ++i) {
            const auto &t = catalogue_.tracks[i];
            owned_durations.push_back(FormatTime(t.duration_seconds));
            items.push_back({static_cast<double>(i), t.title, t.artist, owned_durations.back(),
                             i == track_, t.favorite});
        }
    }

    const auto elapsed_sec =
        static_cast<std::uint32_t>(std::round(progress_ * static_cast<double>(duration_sec)));
    const std::string elapsed = FormatTime(elapsed_sec);
    const std::string total = FormatTime(duration_sec);

    const auto batch = writer_.Batch();
    writer_.SetVideoMode(video_mode_);
    writer_.SetTitle(title);
    writer_.SetArtist(artist);
    writer_.SetCoverUri(cover);
    writer_.SetElapsedText(elapsed);
    writer_.SetDurationText(total);
    writer_.SetProgress(progress_);
    writer_.SetVolume(volume_);
    writer_.SetPlaying(playing_);
    writer_.SetRepeatOn(repeat_);
    writer_.SetFavorite(fav);
    writer_.SetShowLibrary(library_);
    writer_.SetStatus(status_);
    writer_.SetTracks(items);
}

} // namespace prism::music
