#ifndef PRISM_CONTRACTS_APP_CONTROL_H
#define PRISM_CONTRACTS_APP_CONTROL_H

#include <stddef.h>
#include <stdint.h>

/* Optional in-process module ABI views. All arrays and strings are borrowed
 * only for the enclosing callback. WM identities are unrelated to Scene IDs. */
typedef struct PrismLogicalPointV1 {
    double x, y;
} PrismLogicalPointV1;

typedef struct PrismLogicalRectV1 {
    double x, y, width, height;
} PrismLogicalRectV1;

enum PrismGesturePhaseV1 {
    PRISM_GESTURE_BEGIN_V1 = 0,
    PRISM_GESTURE_UPDATE_V1 = 1,
    PRISM_GESTURE_END_V1 = 2,
    PRISM_GESTURE_CANCEL_V1 = 3
};

typedef struct PrismGestureEventV1 {
    uint32_t struct_size;
    uint32_t phase;
    uint64_t gesture_id;
    uint32_t node_index, node_generation;
    const char *action;
    size_t action_size;
    uint64_t seat, device, device_generation;
    uint32_t touch;
    int32_t contact;
    uint32_t serial;
    PrismLogicalPointV1 start, position;
    PrismLogicalPointV1 local_start, local_position;
    PrismLogicalRectV1 target_bounds, parent_bounds;
    uint64_t monotonic_ns, snapshot_scene, snapshot_version;
} PrismGestureEventV1;

typedef struct PrismLayoutOutputV1 {
    uint64_t id;
    const char *name;
    size_t name_size;
    PrismLogicalRectV1 bounds;
    double scale;
    uint32_t primary, supported;
} PrismLayoutOutputV1;

enum PrismLayoutGroupModeV1 {
    PRISM_LAYOUT_GROUP_NORMAL_V1 = 0,
    PRISM_LAYOUT_GROUP_IMMERSIVE_V1 = 1
};

enum PrismLayoutPresetV1 {
    PRISM_LAYOUT_PRESET_AUTO_BSP_V1 = 0,
    PRISM_LAYOUT_PRESET_MASTER_STACK_V1 = 1,
    PRISM_LAYOUT_PRESET_COLUMNS_V1 = 2,
    PRISM_LAYOUT_PRESET_ROWS_V1 = 3,
    PRISM_LAYOUT_PRESET_GRID_V1 = 4
};

typedef struct PrismLayoutWorkspaceV1 {
    uint64_t id, root, output;
    const char *name;
    size_t name_size;
    uint32_t active, mode; /* PrismLayoutGroupModeV1. */
    uint64_t mode_revision;
    uint32_t preset; /* PrismLayoutPresetV1. */
    const char *preset_id;
    size_t preset_id_size;
} PrismLayoutWorkspaceV1;

enum PrismLayoutNodeKindV1 { PRISM_LAYOUT_NODE_CONTAINER_V1 = 0, PRISM_LAYOUT_NODE_VIEW_V1 = 1 };

#define PRISM_USER_WALLPAPER_URI_PREFIX "user-wallpaper:"
#define PRISM_USER_WALLPAPER_TMP_DIR "/tmp/prism-wallpapers"

typedef struct PrismLayoutNodeV1 {
    uint64_t id, parent, workspace;
    uint32_t kind;        /* PrismLayoutNodeKindV1. */
    uint32_t arrangement; /* None, Horizontal, Vertical, Tabbed, Stacked. */
    const uint64_t *children;
    size_t children_size;
    PrismLogicalRectV1 tile_bounds, target_bounds, committed_bounds, header_bounds;
    double width_fraction, height_fraction;
    uint64_t instance_id;
    const char *app_id;
    size_t app_id_size;
    const char *title;
    size_t title_size;
    uint32_t focused, visible, fullscreen, has_committed, placeholder;
    uint32_t interactive_placeholder;
    uint32_t placeholder_slot_id;
} PrismLayoutNodeV1;

typedef struct PrismLayoutMinimizedViewV1 {
    uint64_t node_id;
    uint64_t workspace;
    uint64_t instance_id;
    const char *app_id;
    size_t app_id_size;
    const char *title;
    size_t title_size;
} PrismLayoutMinimizedViewV1;

typedef struct PrismLayoutPopoverTargetV1 {
    uint64_t node_id;
    PrismLogicalRectV1 anchor_bounds;
    uint32_t open;
} PrismLayoutPopoverTargetV1;

typedef struct PrismLayoutBoundaryV1 {
    uint64_t id, parent, first, second, workspace;
    uint32_t axis; /* X = 0, Y = 1. */
    PrismLogicalRectV1 bounds;
    uint32_t visible, resizable;
} PrismLayoutBoundaryV1;

typedef struct PrismLayoutStateV1 {
    uint32_t struct_size;
    uint32_t status; /* Current = 0, Denied = 1, Disconnected = 2. */
    uint64_t subscription_id;
    uint64_t wm_session, revision, topology_revision, layout_revision, focus_revision;
    uint64_t active_instance;
    const PrismLayoutOutputV1 *outputs;
    size_t outputs_size;
    const PrismLayoutWorkspaceV1 *workspaces;
    size_t workspaces_size;
    const PrismLayoutNodeV1 *nodes;
    size_t nodes_size;
    const PrismLayoutBoundaryV1 *boundaries;
    size_t boundaries_size;
    uint64_t ai_target_node_id;
    uint32_t ai_active;
    const char *ai_activity_label;
    size_t ai_activity_label_size;
    uint32_t overview_active;
    PrismLogicalRectV1 overview_stage_bounds;
    const PrismLayoutMinimizedViewV1 *minimized_views;
    size_t minimized_views_size;
    PrismLayoutPopoverTargetV1 layout_popover;
    uint32_t fullscreen_bar_visible;
    uint64_t fullscreen_node_id;
} PrismLayoutStateV1;

enum PrismLayoutOperationV1 { PRISM_LAYOUT_GROUP_GESTURE_V1 = 0 };

enum PrismLayoutIntentV1 {
    PRISM_LAYOUT_INTENT_NONE_V1 = 0,
    PRISM_LAYOUT_ENTER_IMMERSIVE_V1 = 1,
    PRISM_LAYOUT_EXIT_IMMERSIVE_V1 = 2
};

typedef struct PrismLayoutTargetV1 {
    uint64_t wm_session, output, workspace, root, boundary;
    uint64_t topology_revision, layout_revision;
} PrismLayoutTargetV1;

/* Begin is accepted only inside the corresponding on_gesture Begin callback.
 * Host mirrors subsequent Update/End/Cancel, including pending-ack coalescing.
 * During the End callback a matching End command selects its final intent.
 * Cancel may be requested at any time for an owned active gesture.
 * Module code never supplies serial, position, session or sequence credentials. */
typedef struct PrismLayoutCommandV1 {
    uint32_t struct_size;
    uint64_t gesture_id;
    uint32_t phase; /* Begin, End or Cancel from PrismGesturePhaseV1. */
    uint32_t operation;
    uint32_t intent;
    PrismLayoutTargetV1 target; /* Used only by Begin. */
} PrismLayoutCommandV1;

enum PrismLayoutStatusV1 {
    PRISM_LAYOUT_BEGAN_V1 = 0,
    PRISM_LAYOUT_UPDATED_V1 = 1,
    PRISM_LAYOUT_ENDED_V1 = 2,
    PRISM_LAYOUT_CANCELLED_V1 = 3,
    PRISM_LAYOUT_REJECTED_V1 = 4
};

enum PrismWorkspaceCommandOpV1 {
    PRISM_WORKSPACE_TOGGLE_OVERVIEW_V1 = 1,
    PRISM_WORKSPACE_ENTER_OVERVIEW_V1 = 2,
    PRISM_WORKSPACE_EXIT_OVERVIEW_V1 = 3,
    PRISM_WORKSPACE_SWITCH_V1 = 4,
    PRISM_WORKSPACE_SWITCH_RELATIVE_V1 = 5,
    PRISM_WORKSPACE_CREATE_V1 = 6,
    PRISM_WORKSPACE_REMOVE_V1 = 7,
    PRISM_WORKSPACE_FOCUS_NODE_V1 = 8,
    PRISM_WORKSPACE_APPLY_PRESET_V1 = 9,
    PRISM_WORKSPACE_SET_PRESET_ID_V1 = 10,
    PRISM_WORKSPACE_MINIMIZE_NODE_V1 = 11,
    PRISM_WORKSPACE_RESTORE_NODE_V1 = 12,
    PRISM_WORKSPACE_TOGGLE_FULLSCREEN_NODE_V1 = 13,
    PRISM_WORKSPACE_CLOSE_NODE_V1 = 14,
    PRISM_WORKSPACE_APPLY_TEMPLATE_SLOT_V1 = 15,
    PRISM_WORKSPACE_FLIP_AXIS_V1 = 16,
    PRISM_WORKSPACE_EQUALIZE_V1 = 17,
    PRISM_WORKSPACE_DISMISS_PLACEHOLDER_V1 = 18,
    PRISM_WORKSPACE_DISMISS_LAYOUT_POPOVER_V1 = 19,
    PRISM_WORKSPACE_SET_WINDOW_ANCHOR_V1 = 20,
    PRISM_WORKSPACE_LAUNCH_INTO_SLOT_V1 = 21
};

typedef struct PrismWorkspaceCommandV1 {
    uint32_t struct_size;
    uint32_t op; /* PrismWorkspaceCommandOpV1. */
    int32_t delta;
    uint64_t node_id;
    const char *workspace_name;
    size_t workspace_name_size;
    const char *preset_id;
    size_t preset_id_size;
    PrismLogicalRectV1 anchor_rect;
} PrismWorkspaceCommandV1;

enum PrismLayoutErrorV1 {
    PRISM_LAYOUT_ERROR_NONE_V1 = 0,
    PRISM_LAYOUT_UNAUTHORIZED_V1 = 1,
    PRISM_LAYOUT_STALE_SESSION_V1 = 2,
    PRISM_LAYOUT_STALE_TARGET_V1 = 3,
    PRISM_LAYOUT_STALE_LAYOUT_V1 = 4,
    PRISM_LAYOUT_INVALID_INPUT_V1 = 5,
    PRISM_LAYOUT_BUSY_V1 = 6,
    PRISM_LAYOUT_INVALID_SEQUENCE_V1 = 7,
    PRISM_LAYOUT_UNKNOWN_SESSION_V1 = 8,
    PRISM_LAYOUT_UNSUPPORTED_V1 = 9,
    PRISM_LAYOUT_EXPIRED_V1 = 10,
    PRISM_LAYOUT_DISCONNECTED_V1 = 11
};

typedef struct PrismLayoutControlResultV1 {
    uint32_t struct_size;
    uint64_t request_id, gesture_id, session_id, sequence;
    uint32_t status, error;
    uint64_t revision, topology_revision, layout_revision;
    PrismLogicalPointV1 position;
    uint32_t applied;
} PrismLayoutControlResultV1;

#endif
