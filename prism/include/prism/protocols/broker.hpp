#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::proto::broker {

inline constexpr std::string_view kServiceName = "prism.broker";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    ListServices = 1,
    DescribeService = 2,
    GetAuditLog = 3,
    RegisterClientContext = 4,
    RegisterWorkerIdentity = 5,
    RevokeWorkerIdentity = 6,
};

struct ServiceSummary {
    std::uint32_t service_id{0};
    std::string name;
    std::string summary;
    bool implemented{true};
    std::uint32_t method_count{0};
};

struct ListServicesReply {
    std::vector<ServiceSummary> services;
};

struct ListServices {
    static constexpr std::string_view kServiceName = broker::kServiceName;
    static constexpr svc::ServiceId kServiceId = broker::kServiceId;
    static constexpr std::string_view kMethodName = "broker.list_services";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ListServices);
    using Reply = ListServicesReply;
};

struct MethodSchema {
    std::uint32_t method_id{0};
    std::string name;
    std::string capability;
    std::string risk;
    std::string mode;
    std::string input_schema;
    std::string output_schema;
    std::string summary;
};

struct DescribeReply {
    std::uint32_t service_id{0};
    std::string name;
    std::string summary;
    bool implemented{true};
    std::vector<MethodSchema> methods;
};

struct Describe {
    static constexpr std::string_view kServiceName = broker::kServiceName;
    static constexpr svc::ServiceId kServiceId = broker::kServiceId;
    static constexpr std::string_view kMethodName = "broker.describe";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::DescribeService);
    using Reply = DescribeReply;

    std::uint32_t service_id{0};
};

struct AuditEntry {
    std::uint64_t timestamp_ms{0};
    std::uint32_t pid{0};
    std::string app_id;
    std::uint32_t service_id{0};
    std::uint32_t method_id{0};
    std::uint32_t status_code{0};
    std::string detail;
};

struct AuditLogReply {
    std::vector<AuditEntry> entries;
};

struct GetAuditLog {
    static constexpr std::string_view kServiceName = broker::kServiceName;
    static constexpr svc::ServiceId kServiceId = broker::kServiceId;
    static constexpr std::string_view kMethodName = "broker.audit_log";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GetAuditLog);
    using Reply = AuditLogReply;
};

struct RegisterContextReply {
    bool accepted{false};
    std::uint32_t pid{0};
    std::uint32_t uid{0};
};

struct RegisterContext {
    static constexpr std::string_view kServiceName = broker::kServiceName;
    static constexpr svc::ServiceId kServiceId = broker::kServiceId;
    static constexpr std::string_view kMethodName = "broker.register_context";
    static constexpr std::uint32_t kMethodId =
        static_cast<std::uint32_t>(Method::RegisterClientContext);
    using Reply = RegisterContextReply;

    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};
};

struct RegisterWorkerReply {
    bool accepted{false};
    std::uint32_t worker_pid{0};
};

struct RegisterWorker {
    static constexpr std::string_view kServiceName = broker::kServiceName;
    static constexpr svc::ServiceId kServiceId = broker::kServiceId;
    static constexpr std::string_view kMethodName = "broker.register_worker";
    static constexpr std::uint32_t kMethodId =
        static_cast<std::uint32_t>(Method::RegisterWorkerIdentity);
    using Reply = RegisterWorkerReply;

    std::uint32_t worker_pid{0};
    std::string app_id;
    std::vector<std::string> capabilities;
    bool privileged{false};
};

struct RevokeWorkerReply {
    bool revoked{false};
};

struct RevokeWorker {
    static constexpr std::string_view kServiceName = broker::kServiceName;
    static constexpr svc::ServiceId kServiceId = broker::kServiceId;
    static constexpr std::string_view kMethodName = "broker.revoke_worker";
    static constexpr std::uint32_t kMethodId =
        static_cast<std::uint32_t>(Method::RevokeWorkerIdentity);
    using Reply = RevokeWorkerReply;

    std::uint32_t worker_pid{0};
};

inline void to_json(nlohmann::json &j, const ListServices &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, ListServices &)
{
}

inline void to_json(nlohmann::json &j, const GetAuditLog &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, GetAuditLog &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ServiceSummary, service_id, name, summary,
                                                implemented, method_count)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListServicesReply, services)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MethodSchema, method_id, name, capability, risk,
                                                mode, input_schema, output_schema, summary)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DescribeReply, service_id, name, summary,
                                                implemented, methods)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Describe, service_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AuditEntry, timestamp_ms, pid, app_id, service_id,
                                                method_id, status_code, detail)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AuditLogReply, entries)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterContextReply, accepted, pid, uid)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterContext, app_id, capabilities, privileged)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterWorkerReply, accepted, worker_pid)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RegisterWorker, worker_pid, app_id, capabilities,
                                                privileged)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RevokeWorkerReply, revoked)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RevokeWorker, worker_pid)

} // namespace prism::proto::broker
