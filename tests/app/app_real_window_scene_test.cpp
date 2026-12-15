// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Real Windows framework-window association gate. The page builder must receive
// the associated wy_window scene context, create its root there, and the runtime
// must not destroy the application-owned native window on unregister. A host
// without an interactive desktop returns 77 instead of faking the evidence.

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

struct PageProbe {
  int builds = 0;
  wy_app_window window = 0;
  wy_context* scene = nullptr;
  wy_component root = 0;
};

constexpr wy_color kPageFill{20, 120, 220, 255};

wy_status WY_CALL BuildScenePage(void* user, const wy_app_page_context* context,
                                 wy_component* out_root) {
  PageProbe* probe = static_cast<PageProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr ||
      context->scene_context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->window = context->window;
  probe->scene = context->scene_context;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_COMPONENT;
  desc.parent = context->parent;
  wy_style style = {};
  wy_style_init(&style);
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 160.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 100.0f;
  style.background = kPageFill;
  desc.style = &style;
  wy_component root = 0;
  const wy_status status =
      wy_component_create(context->scene_context, &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

wy_status WY_CALL PageLifecycleNoop(void* user,
                                    const wy_app_page_context* context) {
  (void)user;
  (void)context;
  return WY_OK;
}

struct ComponentSceneProbe {
  wy_context* scene = nullptr;
  wy_component root = 0;
  int builds = 0;
};

wy_status WY_CALL BuildWindowComponent(
    void* user, const wy_app_component_build_context* context,
    wy_component* out_root) {
  ComponentSceneProbe* probe = static_cast<ComponentSceneProbe*>(user);
  if (probe == nullptr || context == nullptr || out_root == nullptr ||
      context->scene_context == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  ++probe->builds;
  probe->scene = context->scene_context;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = context->parent;
  wy_component root = 0;
  const wy_status status =
      wy_component_create(context->scene_context, &desc, &root);
  if (status != WY_OK) {
    return status;
  }
  probe->root = root;
  *out_root = root;
  return WY_OK;
}

bool PixelIs(const uint8_t* pixels, uint32_t stride, int x, int y,
             wy_color color) {
  if (pixels == nullptr) {
    return false;
  }
  const uint8_t* pixel =
      pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
  return pixel[0] == color.r && pixel[1] == color.g && pixel[2] == color.b &&
         pixel[3] == color.a;
}

}  // namespace

int main() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 480;
  config.height = 320;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.headless = 0;
  config.allow_software_fallback = 1;
  wy_context* ctx = nullptr;
  if (wy_context_create_ex(&config, &ctx) != WY_OK || ctx == nullptr) {
    std::printf("real window scene skipped: context unavailable\n");
    return 77;
  }
  if (wy_context_get_display_count(ctx) == 0) {
    std::printf("real window scene skipped: no display adapter\n");
    wy_context_destroy(ctx);
    return 77;
  }

  wy_window_desc window_desc = {};
  wy_window_desc_init(&window_desc);
  window_desc.title = "wenyi app scene association";
  window_desc.width = 360;
  window_desc.height = 240;
  window_desc.hidden = 1;
  wy_window* first_native = nullptr;
  if (wy_window_create(ctx, &window_desc, &first_native) != WY_OK ||
      first_native == nullptr) {
    std::printf("real window scene skipped: framework window unavailable\n");
    wy_context_destroy(ctx);
    return 77;
  }
  window_desc.title = "wenyi app scene association secondary";
  window_desc.width = 320;
  window_desc.height = 200;
  wy_window* native = nullptr;
  if (wy_window_create(ctx, &window_desc, &native) != WY_OK ||
      native == nullptr) {
    std::printf("real window scene skipped: secondary window unavailable\n");
    wy_window_destroy(first_native);
    wy_context_destroy(ctx);
    return 77;
  }
  window_desc.title = "wenyi app scene association child";
  window_desc.width = 300;
  window_desc.height = 180;
  wy_window* child_native = nullptr;
  if (wy_window_create(ctx, &window_desc, &child_native) != WY_OK ||
      child_native == nullptr) {
    std::printf("real window scene skipped: child window unavailable\n");
    wy_window_destroy(native);
    wy_window_destroy(first_native);
    wy_context_destroy(ctx);
    return 77;
  }

  wy_context* scene = wy_window_context(native);
  if (scene == nullptr || scene == ctx || scene == wy_window_context(first_native)) {
    std::printf("real window scene skipped: associated scene unavailable\n");
    wy_window_destroy(child_native);
    wy_window_destroy(native);
    wy_window_destroy(first_native);
    wy_context_destroy(ctx);
    return 77;
  }

  wy_app_config app_config = {};
  wy_app_config_init(&app_config);
  app_config.context = ctx;
  wy_app* app = nullptr;
  WY_TEST_CHECK_EQ(wy_app_create(&app_config, &app), WY_OK);
  WY_TEST_CHECK(app != nullptr);
  if (app == nullptr) {
    wy_window_destroy(native);
    wy_window_destroy(first_native);
    wy_context_destroy(ctx);
    return 1;
  }

  wy_app_window_desc runtime_desc = {};
  runtime_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  runtime_desc.id = 4000;
  runtime_desc.native_window = native;
  runtime_desc.name = wy_str{12, WY_STR_STATIC, "native-scene"};
  wy_app_window runtime_window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &runtime_desc, &runtime_window),
                   WY_OK);
  WY_TEST_CHECK_EQ(runtime_window, 4000);
  wy_app_window_info window_info = {};
  window_info.struct_size = WY_APP_WINDOW_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, runtime_window, &window_info),
                   WY_OK);
  WY_TEST_CHECK_EQ(window_info.native_attached, 1);

  PageProbe probe;
  wy_app_page_ops ops = {};
  ops.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops.build = BuildScenePage;
  ops.enter = PageLifecycleNoop;
  ops.leave = PageLifecycleNoop;
  ops.dispose = PageLifecycleNoop;
  ops.user = &probe;
  wy_app_route_desc route_desc = {};
  route_desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  route_desc.id = 4100;
  route_desc.path = wy_str{6, WY_STR_STATIC, "/scene"};
  route_desc.name = wy_str{10, WY_STR_STATIC, "page.scene"};
  route_desc.ops = &ops;
  wy_app_route route = 0;
  WY_TEST_CHECK_EQ(wy_app_route_register(app, &route_desc, &route), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_router_navigate(app, runtime_window, route,
                                                 nullptr, 0),
                   WY_OK);
  WY_TEST_CHECK_EQ(probe.builds, 1);
  WY_TEST_CHECK_EQ(probe.window, runtime_window);
  WY_TEST_CHECK_EQ(probe.scene, scene);
  WY_TEST_CHECK(probe.root != 0);
  WY_TEST_CHECK_EQ(wy_component_is_valid(scene, probe.root), 1);
  // The page root is rendered by the associated native window. This is real
  // scene-association evidence, not only headless bookkeeping.
  WY_TEST_CHECK_EQ(wy_window_show(native, 1), WY_OK);
  WY_TEST_CHECK(wy_window_commit(native, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_window_present(native), WY_OK);
  wy_image* image = nullptr;
  WY_TEST_CHECK_EQ(wy_window_capture(native, &image), WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(pixels != nullptr);
    WY_TEST_CHECK(width >= 32 && height >= 32);
    WY_TEST_CHECK(PixelIs(pixels, stride, 8, 8, kPageFill));
    wy_image_release(image);
  }

  wy_app_page page = 0;
  wy_app_route current_route = 0;
  WY_TEST_CHECK_EQ(
      wy_app_window_router_current(app, runtime_window, &page, &current_route),
      WY_OK);
  WY_TEST_CHECK_EQ(current_route, route);
  wy_app_window page_window = 0;
  WY_TEST_CHECK_EQ(wy_app_page_get_window(app, page, &page_window), WY_OK);
  WY_TEST_CHECK_EQ(page_window, runtime_window);
  wy_component page_root = 0;
  WY_TEST_CHECK_EQ(wy_app_page_get_root(app, page, &page_root), WY_OK);
  WY_TEST_CHECK_EQ(page_root, probe.root);

  // Application component builders use the associated window scene context
  // when created for a window or parented under its scene.
  ComponentSceneProbe component_probe;
  wy_app_component_def_desc component_def_desc = {};
  component_def_desc.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  component_def_desc.id = 4200;
  component_def_desc.name = wy_str{16, WY_STR_STATIC, "window.component"};
  component_def_desc.build = BuildWindowComponent;
  component_def_desc.user = &component_probe;
  component_def_desc.update_policy = WY_APP_COMPONENT_UPDATE_MANUAL;
  wy_app_component_def component_def = 0;
  WY_TEST_CHECK_EQ(
      wy_app_component_def_register(app, &component_def_desc, &component_def),
      WY_OK);
  wy_app_component_instance_desc component_desc = {};
  component_desc.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  component_desc.definition = component_def;
  component_desc.owner = runtime_window;
  wy_app_component_instance window_component = 0;
  WY_TEST_CHECK_EQ(
      wy_app_component_create(app, &component_desc, &window_component), WY_OK);
  WY_TEST_CHECK_EQ(component_probe.scene, scene);
  WY_TEST_CHECK(component_probe.root != 0);
  WY_TEST_CHECK_EQ(wy_component_is_valid(scene, component_probe.root), 1);
  const wy_component window_component_root = component_probe.root;
  wy_app_component_instance_desc child_component_desc = component_desc;
  child_component_desc.owner = 0;
  child_component_desc.parent = window_component_root;
  child_component_desc.key = 11;
  wy_app_component_instance child_component = 0;
  WY_TEST_CHECK_EQ(
      wy_app_component_create(app, &child_component_desc, &child_component),
      WY_OK);
  WY_TEST_CHECK_EQ(component_probe.scene, scene);
  WY_TEST_CHECK(component_probe.root != 0 &&
                component_probe.root != window_component_root);
  WY_TEST_CHECK_EQ(wy_component_is_valid(scene, component_probe.root), 1);
  WY_TEST_CHECK_EQ(wy_app_component_destroy(app, window_component), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_is_valid(scene, window_component_root), 0);

  // Parent/modal metadata forwards through the application-owned native window
  // boundary without the runtime creating or owning a native window.
  wy_app_window_desc parent_runtime_desc = {};
  parent_runtime_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  parent_runtime_desc.id = 4300;
  parent_runtime_desc.native_window = first_native;
  parent_runtime_desc.name = wy_str{13, WY_STR_STATIC, "native-parent"};
  wy_app_window runtime_parent = 0;
  WY_TEST_CHECK_EQ(
      wy_app_window_register(app, &parent_runtime_desc, &runtime_parent), WY_OK);
  wy_app_window_desc child_runtime_desc = {};
  child_runtime_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  child_runtime_desc.id = 4301;
  child_runtime_desc.parent = runtime_parent;
  child_runtime_desc.modal = 1;
  child_runtime_desc.native_window = child_native;
  child_runtime_desc.name = wy_str{12, WY_STR_STATIC, "native-child"};
  wy_app_window runtime_child = 0;
  WY_TEST_CHECK_EQ(
      wy_app_window_register(app, &child_runtime_desc, &runtime_child), WY_OK);
  wy_app_window_info forward_info = {};
  forward_info.struct_size = WY_APP_WINDOW_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, runtime_child, &forward_info),
                   WY_OK);
  WY_TEST_CHECK_EQ(forward_info.parent, runtime_parent);
  WY_TEST_CHECK_EQ(forward_info.modal, 1u);
  WY_TEST_CHECK_EQ(forward_info.native_attached, 1u);
  WY_TEST_CHECK(forward_info.native_parent_forwards >= 1u);
  WY_TEST_CHECK(forward_info.native_modal_forwards >= 1u);
  const uint64_t parent_forwards_before = forward_info.native_parent_forwards;
  const uint64_t modal_forwards_before = forward_info.native_modal_forwards;
  WY_TEST_CHECK_EQ(wy_app_window_sync_native(app, runtime_child), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, runtime_child, &forward_info),
                   WY_OK);
  WY_TEST_CHECK_EQ(forward_info.native_parent_forwards, parent_forwards_before);
  WY_TEST_CHECK_EQ(forward_info.native_modal_forwards, modal_forwards_before);
  // Metadata remains authoritative when an adapter cannot apply a later native
  // reparent/clear operation; logical state still updates without error.
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, runtime_child, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, runtime_child, &forward_info),
                   WY_OK);
  WY_TEST_CHECK_EQ(forward_info.parent, 0u);
  WY_TEST_CHECK_EQ(forward_info.modal, 0u);
  WY_TEST_CHECK(forward_info.native_parent_forwards >= parent_forwards_before);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, runtime_child, runtime_parent, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_get_info(app, runtime_child, &forward_info),
                   WY_OK);
  WY_TEST_CHECK_EQ(forward_info.parent, runtime_parent);
  WY_TEST_CHECK_EQ(forward_info.modal, 1u);
  WY_TEST_CHECK(forward_info.native_parent_forwards >= parent_forwards_before);
  WY_TEST_CHECK(forward_info.native_modal_forwards >= modal_forwards_before);
  WY_TEST_CHECK_EQ(wy_app_window_set_parent(app, runtime_child, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, runtime_child), WY_OK);
  wy_app_window_desc logical_desc = {};
  logical_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  logical_desc.id = 4302;
  logical_desc.name = wy_str{15, WY_STR_STATIC, "logical-window"};
  wy_app_window logical_window = 0;
  WY_TEST_CHECK_EQ(wy_app_window_register(app, &logical_desc, &logical_window),
                   WY_OK);
  // A runtime window without an associated native window has no native target.
  WY_TEST_CHECK_EQ(wy_app_window_sync_native(app, logical_window),
                   WY_ERR_INVALID_STATE);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, logical_window), WY_OK);
  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, runtime_parent), WY_OK);

  // The association is fixed while pages exist; detaching requires unregister
  // or a page-free window.
  WY_TEST_CHECK_EQ(wy_app_window_set_native(app, runtime_window, nullptr),
                   WY_ERR_BUSY);

  WY_TEST_CHECK_EQ(wy_app_window_unregister(app, runtime_window), WY_OK);
  // The runtime does not own or destroy the application native window.
  WY_TEST_CHECK_EQ(wy_window_context(native), scene);
  WY_TEST_CHECK(wy_window_root(native) != 0);
  WY_TEST_CHECK_EQ(wy_component_is_valid(scene, probe.root), 0);

  wy_app_destroy(app);
  wy_window_destroy(child_native);
  wy_window_destroy(native);
  wy_window_destroy(first_native);
  wy_context_destroy(ctx);
  return wenyi_test::Failures() == 0 ? 0 : 1;
}
