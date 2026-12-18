#include "test_support.hpp"

#include "prism/contracts/app_module.h"
#include "prism/launch/package.hpp"
#include "prism/lumen/compiler.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/runtime/blueprint.hpp"

#include <array>
#include <dlfcn.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::array<std::string_view, 7> kBuiltApps = {{
    "prism_desktop",
    "prism_topbar",
    "prism_dock",
    "prism_layout_controls",
    "prism_notepad",
    "demo_settings",
    "demo_player",
}};

struct AbiTestHost {
    prism::lumen::LumenSession session;
    bool ready{false};
    int batches{0};
    int scalar_writes{0};
    int list_writes{0};
    PrismHostApiV1 api{};

    AbiTestHost()
    {
        api.struct_size = sizeof(api);
        api.abi_version = PRISM_APP_ABI_V1;
        api.context = this;
        api.set_binding = &SetBinding;
        api.backend_ready = &BackendReady;
        api.launch_app = &LaunchApp;
        api.schedule_tick = &ScheduleTick;
        api.subscribe_instances = &SubscribeInstances;
        api.select_theme = &SelectTheme;
        api.select_color_scheme = &SelectColorScheme;
        api.submit_work = &SubmitWork;
        api.cancel_work = &CancelWork;
        api.subscribe_layout = &SubscribeLayout;
        api.control_gesture = &ControlGesture;
        api.bind_contract = &BindContract;
        api.begin_state_batch = &BeginStateBatch;
        api.commit_state_batch = &CommitStateBatch;
        api.set_slot_scalar = &SetSlotScalar;
        api.set_slot_list = &SetSlotList;
    }

    static int32_t SetBinding(void *, PrismStringViewV1, PrismValueV1) noexcept
    {
        return 0;
    }

    static int32_t BackendReady(void *c) noexcept
    {
        static_cast<AbiTestHost *>(c)->ready = true;
        return 0;
    }

    static uint64_t LaunchApp(void *, PrismStringViewV1) noexcept
    {
        return 1;
    }

    static int32_t ScheduleTick(void *, uint64_t) noexcept
    {
        return 0;
    }

    static uint64_t SubscribeInstances(void *) noexcept
    {
        return 1;
    }

    static uint64_t SelectTheme(void *, PrismStringViewV1) noexcept
    {
        return 1;
    }

    static uint64_t SelectColorScheme(void *, PrismStringViewV1) noexcept
    {
        return 1;
    }

    static int32_t SubmitWork(void *, const PrismWorkRequestV1 *) noexcept
    {
        return PRISM_WORK_ACCEPTED_V1;
    }

    static int32_t CancelWork(void *, uint64_t) noexcept
    {
        return 0;
    }

    static uint64_t SubscribeLayout(void *, uint32_t) noexcept
    {
        return 1;
    }

    static int32_t ControlGesture(void *, const PrismLayoutCommandV1 *) noexcept
    {
        return 0;
    }

    static int32_t BindContract(void *c, const PrismContractSchemaV1 *schema) noexcept
    {
        auto *self = static_cast<AbiTestHost *>(c);
        std::vector<prism::lumen::ContractSlotSpec> slots;
        for (std::size_t i = 0; i < schema->slot_count; ++i) {
            const auto &s = schema->slots[i];
            slots.push_back({std::string(s.name.data, s.name.size),
                             static_cast<prism::ir::ValueType>(s.value_type),
                             std::string(s.struct_name.data, s.struct_name.size)});
        }
        std::vector<prism::lumen::ContractActionSpec> actions;
        for (std::size_t i = 0; i < schema->action_count; ++i) {
            const auto &a = schema->actions[i];
            actions.push_back({std::string(a.name.data, a.name.size), a.param_count});
        }
        self->session.RegisterModuleSchema(std::move(slots), std::move(actions));
        return 0;
    }

    static int32_t BeginStateBatch(void *c) noexcept
    {
        static_cast<AbiTestHost *>(c)->session.BeginStateBatch();
        return 0;
    }

    static int32_t CommitStateBatch(void *c) noexcept
    {
        auto *self = static_cast<AbiTestHost *>(c);
        ++self->batches;
        self->session.CommitStateBatch();
        return 0;
    }

    static int32_t SetSlotScalar(void *c, uint32_t slot, PrismValueV1 v) noexcept
    {
        auto *self = static_cast<AbiTestHost *>(c);
        ++self->scalar_writes;
        prism::lumen::RuntimeValue rv;
        if (v.kind == PRISM_VALUE_STRING_V1) {
            rv = std::string(v.as.string.data, v.as.string.size);
        } else if (v.kind == PRISM_VALUE_NUMBER_V1) {
            rv = v.as.number;
        } else if (v.kind == PRISM_VALUE_BOOL_V1) {
            rv = (v.as.boolean != 0U);
        } else if (v.kind == PRISM_VALUE_COLOR_V1) {
            rv = v.as.rgba;
        }
        self->session.SetModuleScalar(slot, std::move(rv));
        return 0;
    }

    static int32_t SetSlotList(void *c, uint32_t slot, const PrismListSliceV1 *slice) noexcept
    {
        auto *self = static_cast<AbiTestHost *>(c);
        ++self->list_writes;
        prism::lumen::ListValue list;
        for (std::size_t r = 0; r < slice->row_count; ++r) {
            prism::lumen::StructRow row;
            row.key = slice->rows[r].key;
            for (std::size_t f = 0; f < slice->rows[r].field_count; ++f) {
                const auto &fv = slice->rows[r].fields[f];
                if (fv.kind == PRISM_VALUE_STRING_V1) {
                    row.fields.emplace_back(std::string(fv.as.string.data, fv.as.string.size));
                } else if (fv.kind == PRISM_VALUE_NUMBER_V1) {
                    row.fields.emplace_back(fv.as.number);
                } else if (fv.kind == PRISM_VALUE_BOOL_V1) {
                    row.fields.emplace_back(fv.as.boolean != 0U);
                }
            }
            list.rows.push_back(std::move(row));
        }
        self->session.SetModuleList(slot, std::move(list));
        return 0;
    }
};

} // namespace

int main()
{
    const std::filesystem::path apps_dir(PRISM_APPS_BUILD_DIR);

    for (const auto app_id : kBuiltApps) {
        const std::filesystem::path pkg_dir = apps_dir / app_id;
        const auto pkg = prism::launch::LoadPackage(pkg_dir);
        PRISM_CHECK(pkg.manifest.lumen_ui.has_value());
        PRISM_CHECK(pkg.manifest.lumen_ui->ir_cache.has_value());

        const auto pir_path = pkg_dir / *pkg.manifest.lumen_ui->ir_cache;
        PRISM_CHECK(std::filesystem::is_regular_file(pir_path));
        auto ir = std::make_shared<const prism::ir::CompiledPackageIR>(
            prism::test::ReadPirFile(pir_path));

        AbiTestHost host;
        PRISM_CHECK(host.session.InstallIR(ir).ok);

        void *handle = ::dlopen(pkg.module.c_str(), RTLD_NOW | RTLD_LOCAL);
        PRISM_CHECK(handle != nullptr);

        auto entry = reinterpret_cast<PrismAppEntryV1>(::dlsym(handle, PRISM_APP_ENTRY_V1));
        PRISM_CHECK(entry != nullptr);

        const PrismAppModuleV1 *mod = entry();
        PRISM_CHECK(mod != nullptr && mod->abi_version == PRISM_APP_ABI_V1 && mod->create &&
                    mod->destroy);

        const std::string assets = pkg.assets.string();
        PrismAppInitV1 init{sizeof(init),
                            PRISM_APP_ABI_V1,
                            1,
                            {pkg.manifest.app_id.data(), pkg.manifest.app_id.size()},
                            &host.api,
                            {assets.data(), assets.size()}};
        void *instance = mod->create(&init);
        PRISM_CHECK(instance != nullptr && host.ready);

        // Verify Blueprint builds cleanly after module initialization.
        const auto bp = host.session.BuildBlueprint(pkg.manifest.width, pkg.manifest.height);
        PRISM_CHECK(!bp.children.empty() || !bp.properties.empty());

        mod->destroy(instance);
        ::dlclose(handle);
    }

    std::cout << "prism_app_modules_abi_test: all 7 compiled Lumen app .so modules verified\n";
    return 0;
}
