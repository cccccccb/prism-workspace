#ifndef PRISM_CONTRACTS_APP_MODULE_H
#define PRISM_CONTRACTS_APP_MODULE_H

#include "prism/contracts/app_close.h"
#include "prism/contracts/app_control.h"
#include "prism/contracts/app_service.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRISM_APP_ABI_V1 1u
#define PRISM_APP_ENTRY_V1 "prism_app_module_v1"

/* In-process C ABI. These pointers/structs are never serialized as IPC.
 * Strings are borrowed UTF-8 byte slices, not necessarily NUL terminated.
 * Lifecycle/completion callbacks run on the host event thread. Only the work
 * callback runs on a scheduler worker; modules must not throw across ABI.
 * The module receives state/action APIs, never Wayland/Skia objects. */
typedef struct PrismStringViewV1 {
    const char *data;
    size_t size;
} PrismStringViewV1;

struct PrismListSliceV1;

enum PrismValueKindV1 {
    PRISM_VALUE_STRING_V1 = 1,
    PRISM_VALUE_NUMBER_V1 = 2,
    PRISM_VALUE_BOOL_V1 = 3,
    PRISM_VALUE_COLOR_V1 = 4, /* straight-alpha 0xRRGGBBAA */
    PRISM_VALUE_LIST_V1 = 5   /* nested const PrismListSliceV1* */
};

typedef struct PrismValueV1 {
    uint32_t kind;

    union {
        PrismStringViewV1 string;
        double number;
        uint32_t boolean;
        uint32_t rgba;
        const struct PrismListSliceV1 *list;
    } as;
} PrismValueV1;

/* Opaque, copied task data. Encode values, never object pointers. */
typedef struct PrismBytesViewV1 {
    const uint8_t *data;
    size_t size;
} PrismBytesViewV1;

enum PrismWorkSubmitResultV1 {
    PRISM_WORK_ACCEPTED_V1 = 0,
    PRISM_WORK_BUSY_V1 = 1,
    PRISM_WORK_INVALID_V1 = -1,
    PRISM_WORK_CLOSED_V1 = -2,
    PRISM_WORK_WRONG_THREAD_V1 = -3
};

enum PrismWorkPriorityV1 { PRISM_WORK_CRITICAL_V1 = 0, PRISM_WORK_DEFERRED_V1 = 2 };

enum PrismWorkStatusV1 {
    PRISM_WORK_SUCCEEDED_V1 = 0,
    PRISM_WORK_CANCELLED_V1 = 1,
    PRISM_WORK_FAILED_V1 = 2
};

/* Borrowed only during work(). The result writer copies at most once and is
 * limited by max_result_bytes. cancellation_fd is readable when cancelled;
 * work may poll it with its own IO sources, but must not drain or close it.
 * A worker must not use PrismHostApiV1 or retain any borrowed view/context. */
typedef struct PrismWorkContextV1 {
    uint32_t struct_size;
    void *context;
    int32_t (*is_cancelled)(void *);
    int32_t (*set_result)(void *, PrismBytesViewV1);
    int32_t cancellation_fd;
} PrismWorkContextV1;

typedef int32_t (*PrismWorkFunctionV1)(const PrismWorkContextV1 *, PrismBytesViewV1);

typedef struct PrismWorkRequestV1 {
    uint32_t struct_size;
    uint64_t task_id; /* Module-local nonzero ID; busy until completion dispatch. */
    uint32_t priority;
    uint64_t reserve_bytes; /* Input + maximum result + worker scratch reservation. */
    uint64_t max_result_bytes;
    PrismBytesViewV1 input; /* Host copies before submit_work returns. */
    PrismWorkFunctionV1 work;
} PrismWorkRequestV1;

/* Borrowed during on_work_completed only. Cancellation overrides late success.
 * error_code is work()'s nonzero return value, or -1 for a runtime failure.
 * Zero return with no set_result means an empty success result. */
typedef struct PrismWorkCompletionV1 {
    uint32_t struct_size;
    uint64_t task_id;
    uint32_t status;
    int32_t error_code;
    PrismBytesViewV1 result;
    PrismStringViewV1 detail;
} PrismWorkCompletionV1;

typedef struct PrismSlotSchemaV1 {
    PrismStringViewV1 name;
    uint32_t value_type;
    PrismStringViewV1 struct_name;
} PrismSlotSchemaV1;

typedef struct PrismActionSchemaV1 {
    PrismStringViewV1 name;
    uint32_t param_count;
} PrismActionSchemaV1;

typedef struct PrismContractSchemaV1 {
    uint32_t struct_size;
    const PrismSlotSchemaV1 *slots;
    size_t slot_count;
    const PrismActionSchemaV1 *actions;
    size_t action_count;
} PrismContractSchemaV1;

typedef struct PrismListRowV1 {
    int64_t key;
    const PrismValueV1 *fields;
    size_t field_count;
} PrismListRowV1;

typedef struct PrismListSliceV1 {
    uint32_t struct_size;
    const PrismListRowV1 *rows;
    size_t row_count;
} PrismListSliceV1;

enum PrismListDeltaOpV1 {
    PRISM_LIST_DELTA_REPLACE_ALL_V1 = 0,
    PRISM_LIST_DELTA_UPSERT_V1 = 1,
    PRISM_LIST_DELTA_REMOVE_V1 = 2,
    PRISM_LIST_DELTA_MOVE_V1 = 3,
    PRISM_LIST_DELTA_CLEAR_V1 = 4
};

typedef struct PrismListDeltaV1 {
    uint32_t struct_size;
    uint32_t op;
    int64_t key;
    PrismStringViewV1 string_key;
    uint32_t has_string_key;
    uint32_t target_index;
    const PrismListRowV1 *rows;
    size_t row_count;
} PrismListDeltaV1;

enum PrismSurfaceAnchorTargetKindV1 {
    PRISM_SURFACE_ANCHOR_WINDOW_MINIMIZE_V1 = 1,
    PRISM_SURFACE_ANCHOR_WINDOW_OVERVIEW_V1 = 2
};

typedef struct PrismSurfaceAnchorBindingV1 {
    PrismStringViewV1 anchor_key;
    uint32_t target_kind; /* PrismSurfaceAnchorTargetKindV1 */
    uint64_t target_id;
} PrismSurfaceAnchorBindingV1;

typedef struct PrismHostApiV1 {
    uint32_t struct_size;
    uint32_t abi_version;
    void *context;
    /* Host copies values before returning. Zero means accepted. */
    int32_t (*set_binding)(void *, PrismStringViewV1, PrismValueV1);
    int32_t (*backend_ready)(void *);
    /* Queue an asynchronous platform launch request; zero means rejected.
     * An accepted request ID does not imply that a window was presented. */
    uint64_t (*launch_app)(void *, PrismStringViewV1);
    /* One-shot tick, delay in monotonic nanoseconds; zero means accepted. */
    int32_t (*schedule_tick)(void *, uint64_t);
    /* Optional tail: subscribe once to mapped ordinary window instances. */
    uint64_t (*subscribe_instances)(void *);
    /* Optional tail: select an installed theme ID, or query with an empty ID.
     * Nonzero only means queued; the theme event reports the platform result. */
    uint64_t (*select_theme)(void *, PrismStringViewV1);
    /* Optional tail: select light/dark independently of the material theme. */
    uint64_t (*select_color_scheme)(void *, PrismStringViewV1);
    /* Optional tail. Owner-thread calls only; requires on_work_completed.
     * cancel_work keeps the ID busy until its cancelled completion is dispatched. */
    int32_t (*submit_work)(void *, const PrismWorkRequestV1 *);
    int32_t (*cancel_work)(void *, uint64_t task_id);
    /* Optional control tail. Subscription returns a queued request ID, not a
     * grant. control_gesture returns zero when accepted locally; the typed
     * result reports WM authorization. Ordinary applications receive Denied. */
    uint64_t (*subscribe_layout)(void *, uint32_t enabled);
    int32_t (*control_gesture)(void *, const PrismLayoutCommandV1 *);
    /* Optional close continuation tail. Owner-thread calls only, after a close
     * request has begun; create cannot complete it. Resolve exactly once using
     * REJECT or ACCEPT, never DEFER. A completion is staged until the callback
     * returns and the Host pump consumes it. Synchronous completion from the
     * close callback requires that callback to return DEFER. */
    int32_t (*complete_close)(void *, uint64_t request_id, uint32_t decision);
    /* Optional Lumen late-bound contract and atomic batching tail. */
    int32_t (*bind_contract)(void *, const PrismContractSchemaV1 *);
    int32_t (*begin_state_batch)(void *);
    int32_t (*commit_state_batch)(void *);
    int32_t (*set_slot_scalar)(void *, uint32_t local_slot, PrismValueV1);
    int32_t (*set_slot_list)(void *, uint32_t local_slot, const PrismListSliceV1 *);
    /* Optional generic backend service bus tail (Stage 2.3.5). All calls are
     * non-blocking on the Owner Thread; zero return means rejected. */
    uint64_t (*invoke_service)(void *, const PrismServiceCallV1 *);
    int32_t (*cancel_service_call)(void *, uint64_t request_id);
    uint64_t (*subscribe_service)(void *, uint32_t service_id, uint32_t topic_id,
                                  PrismServiceBytesV1 filter);
    int32_t (*unsubscribe_service)(void *, uint64_t subscription_id);
    /* Optional tail: toggle or close a named Popup (empty closes active popup). */
    int32_t (*toggle_popup)(void *, PrismStringViewV1 popup_for);
    /* Optional tail: open a named Popup anchored at logical window coordinates (x, y). */
    int32_t (*open_popup_at)(void *, PrismStringViewV1 popup_for, double x, double y);
    /* Optional tail: export this window's Wayland xdg-foreign-v2 handle
     * ("wayland:<token>") as a NUL-terminated UTF-8 string into out_buf.
     * Returns byte length excluding NUL, or 0 if unavailable or buffer too small. */
    size_t (*export_parent_window)(void *context, char *out_buf, size_t out_capacity);
    /* Optional tail: trusted shell workspace & overview command (Desktop/Dock/TopBar).
     * Zero means queued; ordinary applications are rejected by the launcher/WM. */
    int32_t (*workspace_command)(void *context, const PrismWorkspaceCommandV1 *command);
    /* Optional tail: incremental DataModel / typed list delta patch (Upsert/Remove/Move/Clear). */
    int32_t (*patch_slot_list)(void *context, uint32_t local_slot, const PrismListDeltaV1 *delta);
    /* Optional tail: compositor-mounted external window decoration surfaces
     * driven by the package's optional Lumen decoration_entry UI. */
    int32_t (*attach_decoration)(void *context, uint64_t node_id);
    int32_t (*detach_decoration)(void *context, uint64_t node_id);
    int32_t (*set_decoration_slot)(void *context, uint64_t node_id, PrismStringViewV1 slot_name,
                                   PrismValueV1 value);
    int32_t (*start_decoration_move)(void *context, uint64_t node_id, uint32_t serial);
    /* Optional tail: bind declarative UI surfaceAnchor keys to typed compositor
     * targets. The Host resolves surface-local geometry directly from Scene layout
     * and submits it atomically over Wayland without exposing coordinates to the module. */
    int32_t (*set_surface_anchor_bindings)(void *context,
                                           const PrismSurfaceAnchorBindingV1 *bindings,
                                           size_t count);
} PrismHostApiV1;

typedef struct PrismAppInitV1 {
    uint32_t struct_size;
    uint32_t abi_version;
    uint64_t instance_id;
    PrismStringViewV1 app_id;
    /* Valid for this module instance until destroy() returns. */
    const PrismHostApiV1 *host;
    /* Optional tail: validated absolute package asset directory. Borrowed only
     * during create(); copy before submitting work. Not a filesystem sandbox. */
    PrismStringViewV1 assets_root;
} PrismAppInitV1;

/* Projected by the host from platform instance events; borrowed for callback.
 * milestone/error values are defined by the launch protocol v1 specification. */
typedef struct PrismLaunchEventV1 {
    uint32_t struct_size;
    uint64_t request_id;
    uint64_t instance_id;
    uint32_t pid;
    uint32_t milestone;
    uint32_t error_code;
    int32_t exit_code;
    PrismStringViewV1 app_id;
    PrismStringViewV1 detail;
} PrismLaunchEventV1;

typedef struct PrismInstanceEventV1 {
    uint32_t struct_size;
    uint64_t subscription_id;
    uint64_t instance_id;
    uint32_t pid;
    uint32_t change; /* Reset=0, Running=1, Stopped=2, SnapshotDone=3 */
    PrismStringViewV1 app_id;
} PrismInstanceEventV1;

typedef struct PrismThemeEventV1 {
    uint32_t struct_size;
    uint64_t request_id;
    uint64_t generation;
    uint32_t status; /* Current=0, Applied=1, Rejected=2 */
    PrismStringViewV1 id;
    PrismStringViewV1 name;
    PrismStringViewV1 detail;
    /* Optional tail; absent in older hosts means dark. */
    PrismStringViewV1 color_scheme;
} PrismThemeEventV1;

enum PrismControlValuePhaseV1 {
    PRISM_CONTROL_PREVIEW_V1 = 0,
    PRISM_CONTROL_COMMIT_V1 = 1,
    PRISM_CONTROL_CANCEL_V1 = 2
};

enum PrismControlCancelReasonV1 {
    PRISM_CONTROL_CANCEL_NONE_V1 = 0,
    PRISM_CONTROL_CANCEL_ESCAPE_V1 = 1,
    PRISM_CONTROL_CANCEL_UNAVAILABLE_V1 = 2,
    PRISM_CONTROL_CANCEL_FOCUS_LOST_V1 = 3,
    PRISM_CONTROL_CANCEL_SUPERSEDED_V1 = 4
};

/* Callback-local node identity; do not retain it across UI replacement.
 * before/value contain only BOOL, NUMBER or STRING; all views are borrowed.
 * revision is the frontend value revision, not a business/database version. */
typedef struct PrismControlValueEventV1 {
    uint32_t struct_size;
    uint32_t node_index;
    uint32_t node_generation;
    uint32_t phase;
    uint32_t cancel_reason;
    uint64_t interaction;
    uint64_t revision;
    PrismStringViewV1 action;
    PrismValueV1 before;
    PrismValueV1 value;
} PrismControlValueEventV1;

typedef struct PrismAppModuleV1 {
    uint32_t struct_size;
    uint32_t abi_version;
    /* create returns NULL on failure; destroy is required. */
    void *(*create)(const PrismAppInitV1 *);
    void (*destroy)(void *);
    /* Optional. All arguments are borrowed for the call only. */
    void (*on_action)(void *, PrismStringViewV1);
    void (*on_tick)(void *, uint64_t monotonic_ns);
    void (*on_launch_event)(void *, const PrismLaunchEventV1 *);
    void (*on_instance_event)(void *, const PrismInstanceEventV1 *);
    void (*on_theme_event)(void *, const PrismThemeEventV1 *);
    /* Optional tail. Result handling and Host API calls stay on the owner thread.
     * create/static constructors must return promptly. destroy runs only after
     * host-managed work has been cancelled and joined; no completion follows it. */
    void (*on_work_completed)(void *, const PrismWorkCompletionV1 *);
    /* Optional tail. All views are borrowed only during these owner callbacks. */
    void (*on_gesture)(void *, const PrismGestureEventV1 *);
    void (*on_layout_state)(void *, const PrismLayoutStateV1 *);
    void (*on_layout_control_result)(void *, const PrismLayoutControlResultV1 *);
    /* Optional owner-thread edit notification; UTF-8 views borrowed for this call.
     * action identifies the editor, text is its complete current value. */
    void (*on_text_edit)(void *, PrismStringViewV1 action, PrismStringViewV1 text);
    /* Optional: return zero to keep the window open, nonzero to accept close. */
    int32_t (*on_close_requested)(void *);
    /* Optional typed value proposal; only set_binding accepts business state. */
    void (*on_control_value)(void *, const PrismControlValueEventV1 *);
    /* Optional close continuation; preferred over on_close_requested when
     * present. Return REJECT, ACCEPT, or DEFER. DEFER keeps the owner alive until
     * complete_close resolves its matching ID. Invalid/throwing callbacks reject
     * the request. A synchronous completion is honored only with DEFER. */
    int32_t (*on_close_request)(void *, const PrismCloseRequestV1 *);
    /* Optional Lumen typed action dispatch. */
    void (*on_typed_action)(void *, uint32_t local_action, const PrismValueV1 *args,
                            size_t arg_count);
    /* Optional generic backend service bus callbacks (Owner Thread only). */
    void (*on_service_reply)(void *, const PrismServiceReplyV1 *);
    void (*on_service_event)(void *, const PrismServiceEventV1 *);
    /* Optional compositor-mounted decoration interaction callbacks (Owner Thread only). */
    void (*on_decoration_action)(void *instance, uint64_t node_id, PrismStringViewV1 action,
                                 uint32_t serial, double local_x, double local_y, double local_w,
                                 double local_h);
    void (*on_decoration_closed)(void *instance, uint64_t node_id);
} PrismAppModuleV1;

typedef const PrismAppModuleV1 *(*PrismAppEntryV1)(void);
#if defined(__GNUC__) || defined(__clang__)
#define PRISM_APP_EXPORT __attribute__((visibility("default")))
#else
#define PRISM_APP_EXPORT
#endif
PRISM_APP_EXPORT const PrismAppModuleV1 *prism_app_module_v1(void);

#ifdef __cplusplus
}
#endif
#endif
