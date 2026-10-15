#include "support/client_owner_task_fixture.hpp"

namespace {
void CheckTaskEndpointsDoNotDriveClientWindowMotion()
{
    for (const bool file : {false, true}) {
        Fixture f;
        const auto identity = f.Begin(file);
        const auto first = f.Current();
        assert(first->task_presentation);
        assert(first->task_presentation->sample_kind ==
               runtime::TaskPresentationSampleKind::Terminal);
        assert(first->task_presentation->endpoint == runtime::TaskPresentationEndpoint::Open);
        AssertNoWindowProjection(*first->display_list);
        assert(!f.Scene().HasActiveAnimations() && !f.app.impl_->HasActiveAnimations());
        assert(!f.app.impl_->NextAnimationDeadlineNs(0));
        assert(!f.app.impl_->AdvanceAnimations(1'000'000'000));
        assert(f.Current() == first);

        f.Submit(first, false);
        assert(f.State().phase == Phase::Opening);
        f.Submit(first);
        assert(f.State().phase == Phase::Open);
        assert(f.app.ActiveOwnerTask()->phase == runtime::TaskPhase::Ready);
        assert(!f.app.impl_->animation_worker_active);
        assert(f.app.CancelOwnerTask(identity));
        f.Take(identity, runtime::TaskOutcome::Cancelled);
        const auto closed = f.Current();
        assert(closed->task_presentation->endpoint == runtime::TaskPresentationEndpoint::Closed);
        assert(closed->task_presentation->sample_kind ==
               runtime::TaskPresentationSampleKind::Terminal);
        assert(f.State().phase == Phase::Closing);
        AssertNoWindowProjection(*closed->display_list);
        f.Submit(closed, false);
        assert(f.State().phase == Phase::Closing);
        f.Submit(closed);
        assert(f.State().phase == Phase::Closed);
        assert(!f.app.impl_->HasActiveAnimations());
    }
}

void CheckLatestRootContentStillUpdatesWhileTaskIsOpen()
{
    Fixture f;
    f.Begin();
    const auto initial = f.Current();
    f.Submit(initial);
    assert(f.app.SetBinding("document", std::string("Updated while the native dialog is open")));
    const auto current = f.Current();
    assert(current->sequence > initial->sequence);
    assert(!contracts::SamePaintCommands(current->display_list->commands,
                                         initial->display_list->commands));
    AssertNoWindowProjection(*current->display_list);
    f.Submit(current);
    assert(f.State().phase == Phase::Open);
}

void CheckStaleEndpointsCannotFinishSuccessor()
{
    Fixture f;
    const auto first = f.Begin();
    const auto opening = f.Current();
    f.Submit(opening);
    assert(f.app.CompleteOwnerTask(first));
    f.Take(first, runtime::TaskOutcome::Success);
    const auto closing = f.Current();
    const auto second = f.Begin(true);
    const auto successor = f.Current();
    assert(successor->task_presentation->identity.cycle >
           opening->task_presentation->identity.cycle);
    f.Submit(closing);
    f.Submit(opening);
    assert(f.State().identity.task == second && f.State().phase == Phase::Opening);
    f.Submit(successor);
    assert(f.State().identity.task == second && f.State().phase == Phase::Open);
}

void CheckGeometryAndResourceAdoptionFencesRemain()
{
    for (const bool geometry : {false, true}) {
        Fixture f;
        f.Begin();
        const auto pending = f.Current();
        if (geometry) {
            f.Resize();
        } else {
            assert(f.app.impl_->commands.RegisterFont({76}, std::string(font_path)));
        }
        f.Submit(pending);
        assert(f.State().phase == Phase::Opening);
        const auto fresh = f.Current();
        assert(fresh->sequence > pending->sequence);
        f.Submit(fresh);
        assert(f.State().phase == Phase::Open);
        AssertNoWindowProjection(*fresh->display_list);
    }
}

void CheckEarlyCancellationAndOwnerRetirement()
{
    Fixture f;
    const auto identity = f.Begin();
    const auto opening = f.Current();
    assert(f.app.CancelOwnerTask(identity));
    f.Take(identity, runtime::TaskOutcome::Cancelled);
    assert(f.State().phase == Phase::Closed);
    f.Submit(opening);
    assert(f.State().phase == Phase::Closed);
    f.Begin();
    f.Submit(f.Current());
    f.app.RetireOwnerTasks();
    assert(f.State().phase == Phase::Closed && !f.app.ActiveOwnerTask());
    assert(!f.app.impl_->HasActiveAnimations());
}
} // namespace

int main()
{
    CheckTaskEndpointsDoNotDriveClientWindowMotion();
    CheckLatestRootContentStillUpdatesWhileTaskIsOpen();
    CheckStaleEndpointsCannotFinishSuccessor();
    CheckGeometryAndResourceAdoptionFencesRemain();
    CheckEarlyCancellationAndOwnerRetirement();
    std::cout << "Client task terminal adoption and WM window motion separation passed\n";
}
