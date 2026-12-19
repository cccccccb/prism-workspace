#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRISM_MCP_PROVIDER_ABI_VERSION 1U
#define PRISM_MCP_PROVIDER_ENTRY_SYMBOL "prism_mcp_provider_entry"

typedef struct PrismMcpProviderHandle PrismMcpProviderHandle;

typedef struct PrismMcpStringBuffer {
    char *data;
    size_t size;
} PrismMcpStringBuffer;

typedef struct PrismMcpProviderVTable {
    uint32_t abi_version;
    const char *provider_id;
    PrismMcpProviderHandle *(*create)(const char *config_json);
    void (*destroy)(PrismMcpProviderHandle *handle);
    int (*invoke)(PrismMcpProviderHandle *handle, const char *tool_name, const char *arguments_json,
                  PrismMcpStringBuffer *out_reply_json);
    int (*overview)(PrismMcpProviderHandle *handle, PrismMcpStringBuffer *out_overview_json);
    int (*describe_dynamic_tools)(PrismMcpProviderHandle *handle,
                                  PrismMcpStringBuffer *out_tools_json);
    void (*free_buffer)(PrismMcpStringBuffer *buffer);
} PrismMcpProviderVTable;

typedef const PrismMcpProviderVTable *(*PrismMcpProviderEntryFn)(void);

#ifdef __cplusplus
}
#endif
