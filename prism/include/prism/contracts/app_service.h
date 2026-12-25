#ifndef PRISM_CONTRACTS_APP_SERVICE_H
#define PRISM_CONTRACTS_APP_SERVICE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRISM_SVC_WIRE_MAGIC 0x50535643u /* "PSVC" */
#define PRISM_SVC_WIRE_VERSION 1u
#define PRISM_SVC_MAX_PAYLOAD_BYTES (4u * 1024u * 1024u)

#define PRISM_SVC_ENV_SOCKET "PRISM_SVC_SOCKET"
#define PRISM_SVC_DEFAULT_SOCKET_NAME "prismd.sock"

#define PRISM_SVC_DOMAIN_SYSTEM_PREFIX "system."
#define PRISM_SVC_DOMAIN_APP_PREFIX "app."

#define PRISM_SVC_CAP_BROKER_INSPECT "broker.inspect"
#define PRISM_SVC_CAP_BROKER_REGISTER_WORKER "broker.register_worker"
#define PRISM_SVC_CAP_BROKER_SET_CONTEXT "broker.set_context"
#define PRISM_SVC_CAP_SETTINGS_READ "settings.read"
#define PRISM_SVC_CAP_SETTINGS_WRITE "settings.write"
#define PRISM_SVC_CAP_SYSTEM_SETTINGS_WRITE "system.settings.write"
#define PRISM_SVC_CAP_FS_READ "fs.read"
#define PRISM_SVC_CAP_FS_WRITE "fs.write"
#define PRISM_SVC_CAP_SYSTEM_INFO "system.info"
#define PRISM_SVC_CAP_APPS_READ "apps.read"
#define PRISM_SVC_CAP_APPS_LAUNCH "apps.launch"
#define PRISM_SVC_CAP_NET_HTTP "net.http"
#define PRISM_SVC_CAP_AUDIO_CONTROL "audio.control"
#define PRISM_SVC_CAP_MEDIA_PLAYBACK "media.playback"
#define PRISM_SVC_CAP_FILE_CHOOSER "file_chooser.use"
#define PRISM_SVC_CAP_DIALOG "dialog.show"
#define PRISM_SVC_CAP_DIALOG_SYSTEM "dialog.system"
#define PRISM_SVC_CAP_NOTIFY "notify.send"
#define PRISM_SVC_CAP_NOTIFY_SYSTEM "notify.system"
#define PRISM_SVC_CAP_FS_GRANT_MINT "fs.grant.mint"
#define PRISM_SVC_CAP_SERVICE_PROVIDE "service.provide"
#define PRISM_SVC_CAP_SERVICE_REGISTER_SYSTEM "service.register_system"
#define PRISM_SVC_CAP_SHELL_PROVIDE "shell.provide"
#define PRISM_SVC_CAP_SHELL_HOST "shell.host"
#define PRISM_SVC_CAP_SHORTCUTS_BIND "shortcuts.bind"
#define PRISM_SVC_CAP_SHORTCUTS_SYSTEM "shortcuts.system"
#define PRISM_SVC_CAP_SHORTCUTS_READ "shortcuts.read"
#define PRISM_SVC_CAP_SHORTCUTS_MANAGE "shortcuts.manage"
#define PRISM_SVC_CAP_SHORTCUTS_COMPOSITOR "shortcuts.compositor"
#define PRISM_SVC_CAP_WM_LAYER_SURFACE "wm.layer_surface"
#define PRISM_SVC_CAP_WM_LAYOUT_CONTROL "wm.layout_control"
#define PRISM_SVC_CAP_WM_WORKSPACE_CONTROL "wm.workspace_control"
#define PRISM_SVC_CAP_PRESETS_READ "presets.read"
#define PRISM_SVC_CAP_PRESETS_WRITE "presets.write"
#define PRISM_SVC_CAP_PRESETS_RECOMMEND "presets.recommend"

enum PrismSvcStatusV1 {
    PRISM_SVC_OK_V1 = 0,
    PRISM_SVC_INVALID_ARGUMENT_V1 = 1,
    PRISM_SVC_PERMISSION_DENIED_V1 = 2,
    PRISM_SVC_REQUIRES_CONFIRMATION_V1 = 3,
    PRISM_SVC_NOT_FOUND_V1 = 4,
    PRISM_SVC_BUSY_V1 = 5,
    PRISM_SVC_TIMEOUT_V1 = 6,
    PRISM_SVC_CANCELLED_V1 = 7,
    PRISM_SVC_UNAVAILABLE_V1 = 8,
    PRISM_SVC_INTERNAL_ERROR_V1 = 9
};

enum PrismSvcFlagV1 {
    PRISM_SVC_FLAG_NONE_V1 = 0u,
    PRISM_SVC_FLAG_JSON_DTO_V1 = 1u << 0,
    PRISM_SVC_FLAG_HAS_FD_V1 = 1u << 1,
    PRISM_SVC_FLAG_STREAM_MORE_V1 = 1u << 2
};

typedef struct PrismServiceBytesV1 {
    const uint8_t *data;
    size_t size;
} PrismServiceBytesV1;

typedef struct PrismServiceStringV1 {
    const char *data;
    size_t size;
} PrismServiceStringV1;

/* Borrowed only for the duration of invoke_service(). Host copies payload
 * bytes and duplicates attached_fd (if >= 0) before returning. */
typedef struct PrismServiceCallV1 {
    uint32_t struct_size;
    uint32_t service_id;
    uint32_t method_id;
    uint32_t flags;
    PrismServiceBytesV1 payload;
    int32_t attached_fd; /* -1 when unused */
} PrismServiceCallV1;

/* Borrowed only during on_service_reply(). Retain attached_fd via dup() if
 * needed past callback return. */
typedef struct PrismServiceReplyV1 {
    uint32_t struct_size;
    uint64_t request_id;
    uint32_t status_code;
    uint32_t flags;
    PrismServiceBytesV1 payload;
    int32_t attached_fd; /* -1 when unused */
    PrismServiceStringV1 diagnostic;
} PrismServiceReplyV1;

/* Borrowed only during on_service_event(). */
typedef struct PrismServiceEventV1 {
    uint32_t struct_size;
    uint64_t subscription_id;
    uint32_t service_id;
    uint32_t topic_id;
    uint32_t flags;
    PrismServiceBytesV1 payload;
    int32_t attached_fd; /* -1 when unused */
} PrismServiceEventV1;

#ifdef __cplusplus
}
#endif
#endif
