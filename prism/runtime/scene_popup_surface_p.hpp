#pragma once

#include "prism/runtime/popup_surface.hpp"
#include "prism/runtime/scene.hpp"

#include "popup_surface_p.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace prism::runtime {
class PopupSurfaceController {
public:
    static std::optional<PopupSurfaceRequest>
    CaptureRequest(Scene &scene, std::uint64_t parent_configure_generation,
                   contracts::LogicalRect parent_window_geometry);

    static std::optional<PopupSurfacePlan> Prepare(const Scene &scene,
                                                   const PopupSurfaceRequest &request,
                                                   const PopupSurfaceConfigure &configure,
                                                   std::string *diagnostic);

    static std::optional<PopupSurfaceRequest>
    BuildPreparedRequest(const Scene &scene, const std::shared_ptr<const SceneSnapshot> &snapshot,
                         const std::shared_ptr<const InputSnapshot> &input,
                         contracts::WindowId window, std::uint64_t parent_configure_generation,
                         contracts::LogicalRect parent_window_geometry,
                         std::shared_ptr<PopupSurfaceSource> &source_out);

    static std::optional<PopupSurfacePlan> PrepareFromSource(const Scene &scene,
                                                             const PopupSurfaceRequest &request,
                                                             const PopupSurfaceConfigure &configure,
                                                             std::string *diagnostic);

private:
    struct ControlDescriptor {
        bool supported{};
        double (*extract_fraction)(const Scene &, const Scene::Node &){};
        std::optional<PopupControlRole> (*extract_part_role)(const Scene::Node &){};
    };

    using GeometryPopulator = bool (*)(const SceneSnapshot &, const Scene::Node &,
                                       contracts::LogicalRect, PopupSurfaceRequest &);

    static constexpr std::size_t kKindCount = static_cast<std::size_t>(Kind::Tooltip) + 1;
    static constexpr std::size_t kSurfaceKindCount = 2;

    static constexpr std::array<ControlDescriptor, kKindCount> MakeControlDescriptors() noexcept;
    static const ControlDescriptor &DescriptorFor(Kind kind) noexcept;
    static bool PopulateGeometry(const SceneSnapshot &snapshot, const Scene::Node &popup,
                                 contracts::LogicalRect parent_window_geometry,
                                 PopupSurfaceRequest &request);
    static bool PopulatePopupGeometry(const SceneSnapshot &snapshot, const Scene::Node &popup,
                                      contracts::LogicalRect parent_window_geometry,
                                      PopupSurfaceRequest &request);
    static bool PopulateDialogGeometry(const SceneSnapshot &snapshot, const Scene::Node &popup,
                                       contracts::LogicalRect parent_window_geometry,
                                       PopupSurfaceRequest &request);
    static void CollectSubtreeControls(const Scene &scene, const Scene::Node &node,
                                       std::vector<PopupControlLayout> &controls);
    static void CollectSubtreeEditors(const Scene &scene, const Scene::Node &node,
                                      std::vector<PopupTextEditorState> &editors);
    static double ExtractSliderFraction(const Scene &scene, const Scene::Node &node);
    static std::optional<PopupControlRole> ExtractSliderPartRole(const Scene::Node &node) noexcept;
    static std::optional<PopupControlRole> ExtractScrollPartRole(const Scene::Node &node) noexcept;
};
} // namespace prism::runtime
