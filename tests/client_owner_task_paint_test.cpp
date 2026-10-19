#include "child_surface_intent_p.hpp"
#include "support/client_owner_task_fixture.hpp"

#include "popup_backdrop_barrier_p.hpp"
#include "prism/contracts/rounded_region.hpp"

namespace {
runtime::PopupSurfaceConfigure Configure(const runtime::PopupSurfaceRequest &request)
{
    return {request.parent_configure_generation,
            1,
            {0, 0, request.desired_geometry.width, request.desired_geometry.height}};
}

void CheckDialogPlanUsesIndependentLatestContent()
{
    for (const bool file : {false, true}) {
        Fixture f;
        const auto identity = f.Begin(file);
        const auto frame = f.Current();
        const auto request = frame->popup_surface_request;
        assert(request && request->kind == runtime::ChildSurfaceKind::Dialog);
        assert(request->popup_token == f.Scene().NativeSurfaceToken());
        assert(request->source && !f.Scene().HasPopupSurfaceAdoption());
        const auto configure = Configure(*request);
        const auto plan = f.Scene().PreparePopupSurface(*request, configure);
        assert(plan && plan->display_list && plan->input_snapshot);
        assert(plan->input_snapshot->scene == 0);
        AssertNoWindowProjection(*plan->display_list);
        AssertNoWindowProjection(*frame->display_list);
        assert(plan->window_geometry.width == request->desired_geometry.width);
        assert(plan->window_geometry.height == request->desired_geometry.height);

        auto mismatched = configure;
        ++mismatched.window_bounds.width;
        assert(!f.Scene().PreparePopupSurface(*request, mismatched));
        assert(f.app.SetBinding("document", std::string("Live owner content during modal")));
        const auto changed = f.Current();
        assert(!contracts::SamePaintCommands(frame->display_list->commands,
                                             changed->display_list->commands));
        assert(changed->popup_surface_request &&
               changed->popup_surface_request->kind == runtime::ChildSurfaceKind::Dialog);
        if (file) {
            auto view = FileView();
            view.status = "Directory contents changed while dialog is visible";
            assert(f.app.UpdateOwnerFileTask(identity, view));
            const auto latest = f.Current();
            const auto updated = f.Scene().PreparePopupSurface(
                *latest->popup_surface_request, Configure(*latest->popup_surface_request));
            assert(updated && !contracts::SamePaintCommands(plan->display_list->commands,
                                                            updated->display_list->commands));
        }
    }
}

void CheckNativePixelBarrierAndRootRestoration()
{
    Fixture f;
    f.Begin();
    const auto fallback = f.Current();
    const auto request = fallback->popup_surface_request;
    assert(request);
    const runtime::PopupSurfaceIdentity candidate{71, 18, 18, 1, 0};
    f.app.impl_->HandlePopupConfigure(
        {fallback->ui, candidate, fallback->sequence, request, Configure(*request)});
    const auto prepared = f.Current();
    assert(prepared->popup_surface_frame && prepared->popup_surface_frame->plan);
    const auto plan = prepared->popup_surface_frame->plan;
    runtime::PopupSubmittedEvent submitted;
    submitted.ui = prepared->ui;
    submitted.identity = candidate;
    submitted.identity.submission_sequence = 1;
    submitted.sequence = prepared->sequence;
    submitted.frame = prepared->popup_surface_frame;
    submitted.pixels = false;
    f.app.impl_->HandlePopupSubmitted(submitted);
    assert(!f.Scene().HasPopupSurfaceAdoption());

    submitted.pixels = true;
    submitted.pixel_submission = {1};
    f.app.impl_->HandlePopupSubmitted(submitted);
    assert(f.Scene().HasPopupSurfaceAdoption());
    const auto excluded = f.Current();
    assert(excluded->popup_surface_excluded == submitted.identity);
    assert(!contracts::SamePaintCommands(fallback->display_list->commands,
                                         excluded->display_list->commands));
    AssertNoWindowProjection(*excluded->display_list);
    assert(f.app.impl_->ui_popup_submitted_frame->plan == plan);

    f.app.impl_->ResetPopupSurface();
    assert(!f.Scene().HasPopupSurfaceAdoption());
    const auto restored = f.Current();
    assert(!restored->popup_surface_excluded.submission_sequence);
    assert(contracts::SamePaintCommands(fallback->display_list->commands,
                                        restored->display_list->commands));
}

void CheckRetiredDialogCannotExcludeSuccessor()
{
    Fixture f;
    const auto first = f.Begin();
    const auto old = f.Current();
    const auto old_request = old->popup_surface_request;
    assert(old_request);
    const auto plan = f.Scene().PreparePopupSurface(*old_request, Configure(*old_request));
    assert(plan);
    assert(f.app.CancelOwnerTask(first));
    f.Take(first, runtime::TaskOutcome::Cancelled);
    const auto second = f.Begin(true);
    const auto fresh = f.Current();
    assert(fresh->popup_surface_request &&
           fresh->popup_surface_request->popup_token != old_request->popup_token);
    assert(!f.Scene().AdoptPopupSurface(*plan, {71, 18, 18, 1, 1}));
    assert(!f.Scene().HasPopupSurfaceAdoption());
    assert(f.app.ActiveOwnerTask()->identity == second);
    AssertNoWindowProjection(*fresh->display_list);
}

void CheckFileUpdatesKeepNativeDialogAndInvalidateOldEpoch()
{
    Fixture f;
    const auto task = f.Begin(true);
    const auto fallback = f.Current();
    const auto request = fallback->popup_surface_request;
    assert(request);
    const runtime::PopupSurfaceIdentity candidate{71, 18, 18, 1, 0};
    f.app.impl_->HandlePopupConfigure(
        {fallback->ui, candidate, fallback->sequence, request, Configure(*request)});
    const auto prepared = f.Current();
    assert(prepared->popup_surface_frame);
    runtime::PopupSubmittedEvent submitted;
    submitted.ui = prepared->ui;
    submitted.identity = candidate;
    submitted.identity.submission_sequence = 1;
    submitted.sequence = prepared->sequence;
    submitted.frame = prepared->popup_surface_frame;
    submitted.pixels = true;
    submitted.pixel_submission = {1};
    f.app.impl_->HandlePopupSubmitted(submitted);
    assert(f.Scene().HasPopupSurfaceAdoption());
    const auto clean = f.Current();
    const auto native_token = f.Scene().NativeSurfaceToken();
    const auto input_epoch = f.Scene().OwnerModalEpoch();
    const auto layout = f.Scene().CaptureLayoutGeometrySnapshot();
    const auto root_input = f.Scene().CaptureInputSnapshot();
    assert(!layout->scene && !layout->version && layout->Find(f.Scene().NativeSurfaceRoot()));
    assert(!root_input->Find(f.Scene().NativeSurfaceRoot()));
    assert(!f.Scene().ApplyInputSnapshot(layout) && !f.Scene().IsInputSnapshotAdopted(*layout));
    const auto cancel = std::find_if(
        layout->nodes.begin(), layout->nodes.end(), [](const runtime::InputSnapshotNode &node) {
            return node.visible && node.action == runtime::kOwnerTaskCancelAction;
        });
    assert(cancel != layout->nodes.end());
    contracts::PointerButtonEvent click{
        window,
        {cancel->bounds.x + cancel->bounds.width / 2, cancel->bounds.y + cancel->bounds.height / 2},
        contracts::PointerButton::Primary,
        contracts::ButtonState::Pressed,
        0,
        1,
        pointer,
        731};
    assert(!f.Scene().HandleInput(click, layout).activation);
    assert(!f.Scene().State(cancel->id).captured);
    click.state = contracts::ButtonState::Released;
    assert(!f.Scene().HandleInput(click, layout).activation);

    auto view = FileView();
    view.status = "Status changed through private preparation";
    assert(f.app.UpdateOwnerFileTask(task, view));
    auto next = f.Current();
    assert(next->popup_surface_frame && f.app.impl_->popup_configuration &&
           f.app.impl_->popup_configuration->identity == candidate);
    assert(f.Scene().OwnerModalEpoch() > input_epoch);
    assert(f.Scene().NativeSurfaceToken() == native_token);
    assert(f.app.ActiveOwnerTask()->phase == runtime::TaskPhase::Preparing);
    const auto refreshed_epoch = f.Scene().OwnerModalEpoch();

    view.loading = true;
    assert(f.app.UpdateOwnerFileTask(task, view));
    next = f.Current();
    assert(next->popup_surface_frame && f.app.impl_->popup_configuration &&
           f.app.impl_->popup_configuration->identity == candidate);
    assert(f.app.ActiveOwnerTask()->identity == task &&
           f.Scene().NativeSurfaceToken() == native_token &&
           f.Scene().OwnerModalEpoch() > refreshed_epoch);
    assert(next->popup_surface_excluded == submitted.identity);
    assert(!f.Scene().HasPopupSurfaceAdoption() && f.Scene().HasPopupSurfacePresentation());
    assert(sdk::SameChildSurfaceIntent(*request, *next->popup_surface_request));
    assert(
        contracts::SamePaintCommands(clean->display_list->commands, next->display_list->commands));
    f.app.impl_->HandlePopupSubmitted(submitted);
    assert(!f.Scene().HasPopupSurfaceAdoption());

    submitted.frame = next->popup_surface_frame;
    submitted.sequence = next->sequence;
    submitted.identity.submission_sequence = 2;
    submitted.pixel_submission = {2};
    f.app.impl_->HandlePopupSubmitted(submitted);
    assert(f.Scene().HasPopupSurfaceAdoption());
    assert(f.app.impl_->ui_popup_submitted_identity.target == candidate.target &&
           f.app.impl_->ui_popup_submitted_identity.configure_generation ==
               candidate.configure_generation);

    assert(f.Scene().SetProperty(f.Scene().NativeSurfaceRoot(), runtime::DslProperty::Clip, true));
    assert(
        f.Scene().SetProperty(f.Scene().NativeSurfaceRoot(), runtime::DslProperty::Radius, 256.0));
    f.Scene().ResolveLayout();
    const auto clipped = f.Scene().CaptureLayoutGeometrySnapshot();
    const auto *clip_root = clipped->Find(f.Scene().NativeSurfaceRoot());
    const auto *clipped_cancel = clipped->Find(cancel->id);
    assert(clip_root && clip_root->clip && clip_root->radius == 256.0 && clipped_cancel);
    const auto &outer = clip_root->bounds;
    const auto &inner = clipped_cancel->bounds;
    assert(inner.x >= outer.x && inner.y >= outer.y &&
           inner.x + inner.width <= outer.x + outer.width &&
           inner.y + inner.height <= outer.y + outer.height);
    const std::array corners{
        contracts::LogicalPoint{inner.x, inner.y},
        contracts::LogicalPoint{inner.x + inner.width, inner.y},
        contracts::LogicalPoint{inner.x, inner.y + inner.height},
        contracts::LogicalPoint{inner.x + inner.width, inner.y + inner.height}};
    assert(std::any_of(corners.begin(), corners.end(), [clip_root](contracts::LogicalPoint point) {
        return !contracts::RoundedRegionContains(point, {clip_root->bounds, clip_root->radius},
                                                 true);
    }));
    view.status = "Clipped controls must still fail layout validation";
    assert(f.app.UpdateOwnerFileTask(task, view));
    tests::FinishOwnerTaskPreparation(*f.app.impl_);
    f.Take(task, runtime::TaskOutcome::Failed);
}

void CheckParentActivationKeepsNativeDialog()
{
    for (const bool already_adopted : {false, true}) {
        Fixture f;
        f.Begin(true);
        const auto fallback = f.Current();
        const auto request = fallback->popup_surface_request;
        assert(request && request->kind == runtime::ChildSurfaceKind::Dialog);
        const runtime::PopupSurfaceIdentity candidate{71, 18, 18, 1, 0};
        f.app.impl_->HandlePopupConfigure(
            {fallback->ui, candidate, fallback->sequence, request, Configure(*request)});
        const auto prepared = f.Current();
        assert(prepared->popup_surface_frame);
        runtime::PopupSubmittedEvent submitted;
        submitted.ui = prepared->ui;
        submitted.identity = candidate;
        submitted.identity.submission_sequence = 1;
        submitted.sequence = prepared->sequence;
        submitted.frame = prepared->popup_surface_frame;
        submitted.pixels = true;
        submitted.pixel_submission = {1};
        std::shared_ptr<const runtime::FramePacket> adopted_root;
        if (already_adopted) {
            f.app.impl_->HandlePopupSubmitted(submitted);
            assert(f.Scene().HasPopupSurfaceAdoption());
            adopted_root = f.Current();
            f.Submit(adopted_root);
        }

        const auto &input = *submitted.frame->plan->input_snapshot;
        const auto cancel = std::find_if(
            input.nodes.begin(), input.nodes.end(), [](const runtime::InputSnapshotNode &node) {
                return node.visible && node.action == runtime::kOwnerTaskCancelAction;
            });
        assert(cancel != input.nodes.end());
        const contracts::PointerButtonEvent down{window,
                                                 {cancel->bounds.x + cancel->bounds.width / 2,
                                                  cancel->bounds.y + cancel->bounds.height / 2},
                                                 contracts::PointerButton::Primary,
                                                 contracts::ButtonState::Pressed,
                                                 0,
                                                 1,
                                                 pointer,
                                                 731};

        auto &app = *f.app.impl_;
        const auto token = f.Scene().NativeSurfaceToken();
        const auto epoch = f.Scene().OwnerModalEpoch();
        const auto configured = app.popup_configuration;
        app.HandleWindowEvent(
            contracts::ConfigureEvent{window, app.ui_metrics, app.ui_configure_count + 1},
            f.Scene().InputGeometry());
        assert(app.popup_configuration &&
               app.popup_configuration->identity == configured->identity &&
               app.popup_configuration->request == configured->request);
        assert(f.Scene().NativeSurfaceToken() == token && f.Scene().OwnerModalEpoch() == epoch);
        assert(f.Scene().HasPopupSurfacePresentation() == already_adopted);
        assert(!f.app.OwnerTaskPresentation()->binding &&
               !f.app.OwnerTaskPresentation()->adopted_sequence);
        if (already_adopted) {
            f.Submit(adopted_root, true, runtime::SubmittedKind::State);
            assert(!f.app.OwnerTaskPresentation()->binding &&
                   !f.app.OwnerTaskPresentation()->adopted_sequence);
            f.Scene().HandlePopupSurfaceInput(down, submitted.identity,
                                              submitted.frame->plan->input_snapshot);
            assert(!f.Scene().State(cancel->id).captured);
        }

        const auto rebound = f.Current();
        assert(rebound->popup_surface_request && rebound->popup_surface_frame);
        assert(rebound->popup_surface_request->parent_configure_generation ==
               std::uint64_t(app.ui_configure_count));
        assert(rebound->popup_surface_frame->plan->configure_generation ==
               candidate.configure_generation);
        assert(rebound->task_presentation &&
               rebound->task_presentation->sample_kind ==
                   runtime::TaskPresentationSampleKind::Terminal &&
               rebound->task_presentation->binding.configure_count == app.ui_configure_count);
        assert(sdk::SameChildSurfaceIntent(*request, *rebound->popup_surface_request));
        if (already_adopted) {
            assert(rebound->popup_surface_excluded == submitted.identity);
            assert(!rebound->input_snapshot->Find(f.Scene().NativeSurfaceRoot()));
            f.Submit(rebound, true, runtime::SubmittedKind::State);
            assert(f.app.OwnerTaskPresentation()->phase == runtime::TaskPresentationPhase::Open);
        } else {
            assert(!rebound->popup_surface_excluded.submission_sequence);
            assert(rebound->input_snapshot->Find(f.Scene().NativeSurfaceRoot()));
        }

        app.HandlePopupSubmitted(submitted);
        assert(app.ui_popup_submitted_identity.submission_sequence == (already_adopted ? 1u : 0u));
        submitted.frame = rebound->popup_surface_frame;
        submitted.sequence = rebound->sequence;
        submitted.identity.submission_sequence = already_adopted ? 2 : 1;
        submitted.pixels = false;
        app.HandlePopupSubmitted(submitted);
        assert(f.Scene().HasPopupSurfaceAdoption() == already_adopted);
        if (!already_adopted) {
            submitted.pixels = true;
            app.HandlePopupSubmitted(submitted);
        }
        assert(f.Scene().HasPopupSurfaceAdoption());
        assert(app.ui_popup_submitted_identity == submitted.identity);
        assert(app.popup_configuration->identity == candidate);
        const auto clean = f.Current();
        const auto &excluded = clean->popup_surface_excluded;
        const bool same_target =
            excluded.worker == submitted.identity.worker &&
            excluded.target == submitted.identity.target &&
            excluded.lifetime == submitted.identity.lifetime &&
            excluded.configure_generation == submitted.identity.configure_generation;
        const bool compatible_sequence =
            excluded.submission_sequence &&
            excluded.submission_sequence <= submitted.identity.submission_sequence;
        const bool input_excluded = !clean->input_snapshot->Find(f.Scene().NativeSurfaceRoot());
        const bool first_sequence_matches = already_adopted || excluded == submitted.identity;
        if (!same_target || !compatible_sequence || !input_excluded || !first_sequence_matches) {
            std::cerr << "Dialog root exclusion already_adopted=" << already_adopted
                      << " frame=" << clean->sequence << " rebound=" << rebound->sequence
                      << " excluded[worker=" << excluded.worker << ",target=" << excluded.target
                      << ",lifetime=" << excluded.lifetime
                      << ",configure=" << excluded.configure_generation
                      << ",submission=" << excluded.submission_sequence
                      << "] child[worker=" << submitted.identity.worker
                      << ",target=" << submitted.identity.target
                      << ",lifetime=" << submitted.identity.lifetime
                      << ",configure=" << submitted.identity.configure_generation
                      << ",submission=" << submitted.identity.submission_sequence
                      << "] input_excluded=" << input_excluded
                      << " presentation=" << f.Scene().HasPopupSurfacePresentation()
                      << " adoption=" << f.Scene().HasPopupSurfaceAdoption()
                      << " dirty=" << static_cast<int>(f.Scene().PendingDirty()) << '\n';
        }
        assert(same_target);
        assert(compatible_sequence);
        assert(input_excluded);
        if (!already_adopted) {
            // The first real child pixels require a newly cleaned root baseline.
            assert(excluded == submitted.identity);
        }
        f.Submit(clean, true,
                 already_adopted ? runtime::SubmittedKind::State : runtime::SubmittedKind::Pixels);
        if (already_adopted) {
            // A newer checked child State uses the older successful clean root pixels.
            assert(app.ui_submitted_frame == adopted_root);
        }
        assert(sdk::CanEnablePopupBackdrop(*clean, app.ui_submitted_frame.get(), submitted.identity,
                                           app.installed_ui, app.ui_configure_count));
        assert(f.app.OwnerTaskPresentation()->adopted_sequence == clean->sequence &&
               f.app.OwnerTaskPresentation()->binding->configure_count == app.ui_configure_count);
        f.Scene().HandlePopupSurfaceInput(down, submitted.identity,
                                          submitted.frame->plan->input_snapshot);
        assert(f.Scene().State(cancel->id).captured);
        f.Scene().CancelInput();

        auto changed = app.ui_metrics;
        if (already_adopted) {
            changed.logical_size.width += 1;
            ++changed.buffer_size.width;
        } else {
            changed.scale = 2;
            changed.buffer_size.width *= 2;
            changed.buffer_size.height *= 2;
        }
        app.HandleWindowEvent(
            contracts::ConfigureEvent{window, changed, app.ui_configure_count + 1},
            f.Scene().InputGeometry());
        assert(!app.popup_configuration && !app.ui_popup_submitted_identity.submission_sequence);
        assert(!f.Scene().HasPopupSurfacePresentation());
        const auto restored = f.Current();
        assert(!restored->popup_surface_excluded.submission_sequence &&
               restored->input_snapshot->Find(f.Scene().NativeSurfaceRoot()));
        app.HandlePopupSubmitted(submitted);
        assert(!f.Scene().HasPopupSurfaceAdoption());
    }
}

} // namespace

int main()
{
    CheckDialogPlanUsesIndependentLatestContent();
    CheckNativePixelBarrierAndRootRestoration();
    CheckRetiredDialogCannotExcludeSuccessor();
    CheckFileUpdatesKeepNativeDialogAndInvalidateOldEpoch();
    CheckParentActivationKeepsNativeDialog();
    std::cout << "Client dialog independent content, pixel adoption and root restoration passed\n";
}
