#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Generate the static API catalog used by examples/cpp_client_demo.

The C ABI inventory is parsed from the public headers so a new export cannot be
silently missed. C++ client/UI declarations are curated because a header parser
cannot decide which declarations are public-facing or how to describe them.
Run from the repository root:

    python tools/generate_demo_api_catalog.py
"""

from __future__ import annotations

import re
import shutil
import subprocess
from pathlib import Path

import check_demo_api_coverage as coverage

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "examples" / "cpp_client_demo" / "api_catalog.hpp"

HEADERS = (
    ("wenyi.h", ROOT / "include" / "wenyi" / "wenyi.h"),
    ("components", ROOT / "include" / "wenyi" / "wenyi_components.h"),
    ("app_runtime", ROOT / "include" / "wenyi" / "wenyi_app.h"),
    ("diagnostics", ROOT / "include" / "wenyi" / "wenyi_diagnostics.h"),
)

CATEGORY_ORDER = [
    "Overview",
    "C ABI · Core Runtime",
    "C ABI · Window",
    "C ABI · Surface & Present",
    "C ABI · Scene & Nodes",
    "C ABI · Text & Images",
    "C ABI · Canvas",
    "C ABI · Components",
    "C ABI · Animation",
    "C ABI · ABI & Registry",
    "C ABI · Error & Thread",
    "C ABI · App Runtime",
    "C ABI · App Components & Pages",
    "C ABI · App Windows & Tasks",
    "C ABI · Diagnostics",
    "C++ Client · Values",
    "C++ Client · Runtime",
    "C++ Client · Events",
    "C++ Client · Helpers",
    "C++ Client · App Runtime",
    "C++ Client · App Components",
    "C++ Client · App Pages",
    "C++ Client · App Windows & Tasks",
    "C++ Client · Diagnostics",
    "C++ UI · App",
    "C++ UI · Layout",
    "C++ UI · Controls",
    "C++ UI · Form",
    "C++ UI · Display",
    "C++ UI · Data & Scroll",
    "C++ UI · Overlays",
    "C++ UI · Reactive",
    "C++ UI · Options",
]

# category: (English title, Chinese title, English usage, Chinese usage)
CATEGORY_INFO = {
    "Overview": (
        "Overview",
        "概览",
        "A complete browser over the public wenyi API. Pick a category from the left sidebar.",
        "公共 wenyi API 的完整浏览器。从左侧列表中选择一个分类。",
    ),
    "C ABI · Core Runtime": (
        "Core Runtime",
        "核心运行时",
        "Runtime lifecycle, configuration, frame loop, buffers and context errors.",
        "运行时生命周期、配置、帧循环、缓冲区与上下文错误。",
    ),
    "C ABI · Window": (
        "Window",
        "窗口",
        "Native window lifecycle, metrics, input, chrome and lifecycle dialogs.",
        "原生窗口的生命周期、度量、输入、窗口装饰与生命周期对话框。",
    ),
    "C ABI · Surface & Present": (
        "Surface & Present",
        "表面与呈现",
        "Surface creation, present-mode negotiation and frame presentation.",
        "表面创建、呈现模式协商与帧呈现。",
    ),
    "C ABI · Scene & Nodes": (
        "Scene & Nodes",
        "场景与节点",
        "Retained scene nodes, style/text properties, focus, accessibility and lazy policy.",
        "保留模式场景节点、样式/文本属性、焦点、无障碍与懒加载策略。",
    ),
    "C ABI · Text & Images": (
        "Text & Images",
        "文本与图像",
        "Fonts, text measurement, textures and image-node creation.",
        "字体、文本度量、纹理与图像节点创建。",
    ),
    "C ABI · Canvas": (
        "Canvas",
        "画布",
        "Retained 2D display-list commands for custom painting.",
        "用于自定义绘制的保留模式 2D 显示列表命令。",
    ),
    "C ABI · Components": (
        "Components",
        "组件",
        "Synchronous component tree API: create, properties, styles, events, actions and queries.",
        "同步组件树 API：创建、属性、样式、事件、动作与查询。",
    ),
    "C ABI · Animation": (
        "Animation",
        "动画",
        "Animation descriptors, playback, pause/stop/seek and status queries.",
        "动画描述、播放、暂停/停止/定位与状态查询。",
    ),
    "C ABI · ABI & Registry": (
        "ABI & Registry",
        "ABI 与注册表",
        "ABI identity, feature support, build/lock identity and metadata registry.",
        "ABI 标识、特性支持、构建/锁定标识与元数据注册表。",
    ),
    "C ABI · Error & Thread": (
        "Error & Thread",
        "错误与线程",
        "Owner-thread checks and structured per-context error state.",
        "所有者线程检查与按上下文记录的结构化错误状态。",
    ),
    "C ABI · App Runtime": (
        "App Runtime",
        "应用运行时",
        "Application runtime lifecycle, AppStore slices, transactions, selectors, subscriptions and bindings.",
        "应用运行时生命周期、AppStore 分片、事务、选择器、订阅与绑定。",
    ),
    "C ABI · App Components & Pages": (
        "App Components & Pages",
        "应用组件与页面",
        "Runtime component definitions and instances, keyed children, effects, error boundaries, contexts, routes, pages, loaders and router stacks.",
        "运行时组件定义与实例、键控子节点、副作用、错误边界、上下文、路由、页面、加载器与路由器栈。",
    ),
    "C ABI · App Windows & Tasks": (
        "App Windows & Tasks",
        "应用窗口与任务",
        "Runtime window registry and native forwarding, the typed in-process message bus, request/reply and owner-thread tasks and timers.",
        "运行时窗口注册表与原生转发、类型化进程内消息总线、请求/回复以及所有者线程任务与定时器。",
    ),
    "C ABI · Diagnostics": (
        "Diagnostics",
        "诊断",
        "Dumps, captures, event injection, versioned snapshots, automation, waits, debug control, replay, diffs, bundles, redaction and crash context.",
        "转储、截图、事件注入、版本化快照、自动化、等待、调试控制、回放、差异、诊断包、脱敏与崩溃上下文。",
    ),
    "C++ Client · Values": (
        "Values",
        "值类型",
        "Plain value types for configuration, status, styles and layout enums.",
        "用于配置、状态、样式与布局枚举的普通值类型。",
    ),
    "C++ Client · Runtime": (
        "Runtime",
        "运行时",
        "Thin RAII wrappers over the C ABI: context, window, scene, components and canvas.",
        "C ABI 之上的轻量 RAII 封装：上下文、窗口、场景、组件与画布。",
    ),
    "C++ Client · Events": (
        "Events",
        "事件",
        "Typed component events delivered by the public component subscriptions.",
        "由公共组件订阅投递的类型化组件事件。",
    ),
    "C++ Client · Helpers": (
        "Helpers",
        "辅助函数",
        "Small free functions for status, ABI, string views and length values.",
        "用于状态、ABI、字符串视图与长度值的小型自由函数。",
    ),
    "C++ Client · App Runtime": (
        "App Runtime",
        "应用运行时",
        "Typed C++ wrappers over the application runtime lifecycle, AppStore, transactions, selectors, subscriptions and bindings.",
        "应用运行时生命周期、AppStore、事务、选择器、订阅与绑定的类型化 C++ 封装。",
    ),
    "C++ Client · App Components": (
        "App Components",
        "应用组件",
        "Typed wrappers for runtime component definitions and instances: props, state, slots, effects, context, keyed children and boundaries.",
        "运行时组件定义与实例的类型化封装：props、state、slots、effects、context、keyed children 与边界。",
    ),
    "C++ Client · App Pages": (
        "App Pages",
        "应用页面",
        "Typed wrappers for routes, pages, async loaders, view state, error boundaries and app/window routers.",
        "路由、页面、异步加载器、视图状态、错误边界与应用/窗口路由器的类型化封装。",
    ),
    "C++ Client · App Windows & Tasks": (
        "App Windows & Tasks",
        "应用窗口与任务",
        "Typed wrappers for the runtime window registry, message bus, request/reply and owner-thread tasks with deterministic clocks.",
        "运行时窗口注册表、消息总线、请求/回复以及带确定性时钟的所有者线程任务的类型化封装。",
    ),
    "C++ Client · Diagnostics": (
        "Diagnostics",
        "诊断",
        "Optional thin C++ wrapper over the separate 54-function diagnostics tier for tools, tests and debugging frontends.",
        "用于工具、测试与调试前端的独立 54 函数诊断层可选轻量 C++ 封装。",
    ),
    "C++ UI · App": (
        "App",
        "应用",
        "Application/window creation and the client-owned frame and event loop.",
        "应用/窗口创建以及客户端拥有的帧与事件循环。",
    ),
    "C++ UI · Layout": (
        "Layout",
        "布局",
        "Composable layout and composition primitives over public components.",
        "基于公共组件的可组合布局与组合原语。",
    ),
    "C++ UI · Controls": (
        "Controls",
        "控件",
        "Basic text and input controls.",
        "基础文本与输入控件。",
    ),
    "C++ UI · Form": (
        "Form",
        "表单",
        "Checkbox, radio, toggle and range controls.",
        "复选框、单选框、开关与滑块控件。",
    ),
    "C++ UI · Display": (
        "Display",
        "展示",
        "Badge, progress and spinner display components.",
        "徽标、进度与加载指示器等展示组件。",
    ),
    "C++ UI · Data & Scroll": (
        "Data & Scroll",
        "数据与滚动",
        "Virtualized list and scroll primitives.",
        "虚拟化列表与滚动原语。",
    ),
    "C++ UI · Overlays": (
        "Overlays",
        "浮层",
        "Modal, notification and tooltip overlays.",
        "模态框、通知与工具提示浮层。",
    ),
    "C++ UI · Reactive": (
        "Reactive",
        "响应式",
        "Observable State<T>, subscriptions and one-way binding helpers.",
        "可观察的 State<T>、订阅与单向绑定辅助函数。",
    ),
    "C++ UI · Options": (
        "Options",
        "选项",
        "Small local component options and text roles.",
        "小型本地组件选项与文本角色。",
    ),
}


def cpp_string(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


def _clean_doc_line(line: str) -> str:
    line = line.strip()
    if line.startswith("///"):
        line = line[3:]
    elif line.startswith("//"):
        line = line[2:]
    elif line.startswith("*"):
        line = line[1:]
    return line.strip()


def parse_functions(path: Path) -> list[dict]:
    text = path.read_text(encoding="utf-8")
    functions: list[dict] = []
    pending: list[str] = []
    doc: list[str] = []
    block_comment = False

    def finish(declaration_lines: list[str], comment_lines: list[str]) -> None:
        declaration = " ".join(part.strip() for part in declaration_lines)
        name = re.search(r"\b(wy_[a-z0-9_]+)\s*\(", declaration)
        if name is None:
            return
        functions.append(
            {
                "name": name.group(1),
                "signature": re.sub(r"\s+", " ", declaration).strip(),
                "comment": " ".join(comment_lines).strip(),
            }
        )

    for raw_line in text.splitlines():
        line = raw_line.strip()
        if pending:
            pending.append(line)
            if ";" in line:
                finish(pending, doc)
                pending = []
                doc = []
            continue
        if block_comment:
            end = line.find("*/")
            if end >= 0:
                doc.append(_clean_doc_line(line[:end]))
                block_comment = False
            else:
                doc.append(_clean_doc_line(line))
            continue
        if line.startswith("///"):
            doc.append(line[3:].strip())
            continue
        if line.startswith("/*"):
            end = line.find("*/", 2)
            if end >= 0:
                doc.append(_clean_doc_line(line[2:end]))
            else:
                doc.append(_clean_doc_line(line[2:]))
                block_comment = True
            continue
        if line.startswith("WY_API"):
            pending = [line]
            if ";" in line:
                finish(pending, doc)
                pending = []
                doc = []
            continue
        if line == "":
            continue
        # A non-API declaration starts here; the pending comment belongs to a
        # struct/type, not to a function.
        doc = []
    return functions


def category_for(name: str, tier: str) -> str:
    if tier == "diagnostics":
        return "C ABI · Diagnostics"
    if tier == "app_runtime":
        if name.startswith(
            (
                "wy_app_component_",
                "wy_app_route_",
                "wy_app_router_",
                "wy_app_window_router_",
                "wy_app_page_",
            )
        ):
            return "C ABI · App Components & Pages"
        if name.startswith(
            (
                "wy_app_window_",
                "wy_app_message_",
                "wy_app_post_task",
                "wy_app_cancel_task",
                "wy_app_pump_tasks",
                "wy_app_pump_messages",
                "wy_app_now_ns",
                "wy_app_set_clock",
            )
        ):
            return "C ABI · App Windows & Tasks"
        return "C ABI · App Runtime"
    if tier == "components":
        if name.startswith(("wy_abi_", "wy_status_name", "wy_error_domain_name", "wy_registry_")):
            return "C ABI · ABI & Registry"
        if name.startswith(("wy_context_is_owner_thread", "wy_context_get_error", "wy_context_clear_error")):
            return "C ABI · Error & Thread"
        if name.startswith("wy_animation_"):
            return "C ABI · Animation"
        if name.startswith(("wy_component_", "wy_value_")):
            return "C ABI · Components"
        return "C ABI · ABI & Registry"
    if name in ("wy_present", "wy_context_present") or name.startswith(("wy_surface_", "wy_context_get_present_stats")):
        return "C ABI · Surface & Present"
    if name.startswith("wy_window_"):
        return "C ABI · Window"
    if name.startswith("wy_canvas_"):
        if name == "wy_canvas_create":
            return "C ABI · Scene & Nodes"
        return "C ABI · Canvas"
    if name.startswith(("wy_component_", "wy_animation_")):
        return "C ABI · Components"
    if name.startswith(("wy_font_", "wy_texture_")):
        return "C ABI · Text & Images"
    if name.startswith(("wy_text_caret_at", "wy_text_offset_at", "wy_text_measure", "wy_text_create",
                        "wy_image_node_create")):
        return "C ABI · Text & Images"
    if name.startswith(("wy_box_", "wy_node_", "wy_style_init", "wy_text_style_init")):
        return "C ABI · Scene & Nodes"
    return "C ABI · Core Runtime"


MODULES_ZH = {
    "context": "上下文", "window": "窗口", "surface": "表面", "node": "节点",
    "canvas": "画布", "component": "组件", "animation": "动画", "text": "文本",
    "font": "字体", "texture": "纹理", "image": "图像", "buffer": "缓冲区",
    "style": "样式", "value": "值", "abi": "ABI", "registry": "注册表",
    "error": "错误", "display": "显示器", "frame": "帧", "present": "呈现",
    "config": "配置", "event": "事件", "box": "盒子",
}
MODULE_PREFIX = {"window", "surface", "component", "animation", "node", "font", "texture", "image"}

VERBS_ZH = {
    "create": "创建", "destroy": "销毁", "init": "初始化", "get": "获取", "set": "设置",
    "query": "查询", "show": "显示", "hide": "隐藏", "resize": "调整", "minimize": "最小化",
    "restore": "还原", "maximize": "最大化", "focus": "聚焦", "raise": "置顶",
    "open": "打开", "save": "保存", "poll": "轮询", "pump": "泵送", "present": "呈现",
    "commit": "提交", "request": "请求", "wait": "等待", "read": "读取", "write": "写入",
    "load": "加载", "release": "释放", "attach": "附加", "detach": "分离", "dump": "转储",
    "capture": "捕获", "inject": "注入", "replay": "回放", "clear": "清除",
    "begin": "开始", "end": "结束", "move": "移动", "line": "连线", "quad": "添加二次曲线",
    "cubic": "添加三次曲线", "close": "闭合", "rect": "添加矩形", "circle": "添加圆形",
    "ellipse": "添加椭圆", "fill": "填充", "stroke": "描边", "clip": "裁剪",
    "translate": "平移", "scale": "缩放", "rotate": "旋转", "blend": "设置混合模式",
    "blur": "设置模糊", "shadow": "设置阴影", "draw": "绘制", "copy": "复制",
    "notify": "通知", "supports": "报告支持", "check": "检查", "is": "检查是否",
    "count": "返回数量", "at": "返回指定项", "reset": "重置", "subscribe": "订阅",
    "unsubscribe": "取消订阅", "invoke": "调用", "seek": "定位", "play": "播放",
    "pause": "暂停", "stop": "停止", "default": "返回默认", "concat": "连接",
    "hit": "命中测试", "needs": "检查是否需要", "should": "检查是否应",
    "frame": "推进", "run": "运行",
}

TOKENS_ZH = {
    "display": "显示器", "count": "数量", "info": "信息", "window": "窗口",
    "metrics": "度量", "mode": "模式", "scale": "缩放", "stats": "统计",
    "damage": "损伤", "rects": "矩形", "custom": "自定义", "chrome": "窗口装饰",
    "hit": "命中", "test": "测试", "drag": "拖动", "system": "系统",
    "menu": "菜单", "file": "文件", "dialog": "对话框", "message": "消息",
    "parent": "父窗口", "modal": "模态", "present": "呈现", "page": "页面",
    "pinch": "捏合", "zoom": "缩放", "cursor": "光标", "pointer": "指针",
    "capture": "捕获", "a11y": "无障碍", "enabled": "开关", "context": "上下文",
    "root": "根节点", "needs": "需要", "title": "标题", "fullscreen": "全屏",
    "style": "样式", "text": "文本", "state": "状态", "provider": "提供器",
    "data": "数据", "many": "多个", "subscribe": "订阅", "unsubscribe": "取消订阅",
    "invoke": "调用", "query": "查询", "action": "动作", "value": "值",
    "buffer": "缓冲区", "image": "图像", "bmp": "BMP", "font": "字体",
    "texture": "纹理", "key": "按键", "wheel": "滚轮", "editing": "编辑",
    "candidates": "候选", "drop": "拖放", "events": "事件", "flags": "标志",
    "tree": "树", "list": "显示列表", "owner": "所有者", "thread": "线程",
    "idle": "空闲", "visible": "可见性", "focus": "焦点", "debug": "调试",
    "name": "名称", "estimated": "预估", "size": "尺寸", "lazy": "懒加载",
    "policy": "策略", "layout": "布局", "theme": "外观", "desc": "描述符",
    "version": "版本", "node": "节点", "ex": "扩展", "quit": "退出",
    "frame": "帧", "event": "事件", "transform": "变换", "opacity": "不透明度",
    "blend": "混合模式", "blur": "模糊半径", "shadow": "阴影", "id": "ID",
}
PHRASES_ZH = {
    "display_count": "显示器数量", "display_info": "显示器信息", "window_count": "窗口数量",
    "last_error": "最近错误", "system_theme": "系统外观", "page_zoom": "页面缩放",
    "pinch_zoom": "捏合缩放", "scale_info": "缩放信息", "frame_stats": "帧统计",
    "present_stats": "呈现统计", "damage_rects": "损伤矩形", "custom_chrome": "自定义窗口装饰",
    "chrome_metrics": "窗口装饰度量", "hit_test_chrome": "窗口装饰命中测试",
    "present_mode": "呈现模式", "file_dialog": "文件对话框", "message_dialog": "消息对话框",
    "system_menu": "系统菜单", "pointer_capture": "指针捕获", "a11y_enabled": "无障碍开关",
    "debug_flags": "调试标志", "debug_name": "调试名称", "estimated_size": "预估尺寸",
    "text_style": "文本样式", "state_style": "状态样式", "data_provider": "数据提供器",
    "owner_thread": "所有者线程", "should_quit": "是否应退出", "needs_frame": "是否需要新帧",
    "caret_at": "光标位置", "offset_at": "文本偏移位置", "font_provider": "字体提供器",
    "display_list": "显示列表", "build_id": "构建标识", "lock_hash": "锁定哈希",
    "domain_name": "错误域名称", "status_name": "状态名称", "image_data": "图像像素数据",
    "text_editing": "输入法编辑", "text_candidates": "输入法候选", "file_drop": "文件拖放",
    "clear_events": "事件记录", "is_owner_thread": "是否位于所有者线程",
    "a11y_action": "无障碍动作",
}

SPECIAL_EN = {
    "wy_version": "Returns the runtime version integer.",
    "wy_context_create_ex": "Creates the runtime and returns an explicit status.",
    "wy_surface_create_ex": "Creates a surface and returns an explicit status.",
    "wy_present": "Presents the last committed frame.",
    "wy_window_restore": "Restores the window from minimized or maximized state.",
    "wy_window_maximize": "Maximizes the window.",
    "wy_window_set_fullscreen": "Sets the window fullscreen state.",
    "wy_window_set_pinch_zoom": "Sets the window pinch-zoom factor.",
    "wy_context_get_page_zoom": "Returns the current page zoom.",
    "wy_context_get_pinch_zoom": "Returns the current pinch zoom.",
    "wy_context_should_quit": "Reports whether the context should quit.",
    "wy_context_last_error": "Returns the last error message for the context.",
    "wy_context_root": "Returns the context scene root.",
    "wy_window_context": "Returns the context that owns the window.",
    "wy_window_root": "Returns the window scene root.",
    "wy_window_needs_frame": "Reports whether the window needs another frame.",
    "wy_abi_query": "Queries the linked ABI identity.",
    "wy_abi_check": "Checks ABI compatibility for a request.",
    "wy_abi_supports": "Reports whether one ABI feature bit is supported.",
    "wy_abi_build_id": "Returns the build identity string.",
    "wy_abi_lock_hash": "Returns the public ABI lock hash.",
    "wy_status_name": "Returns the stable name of a status code.",
    "wy_error_domain_name": "Returns the name of an error domain.",
    "wy_registry_count": "Returns the number of registry entries.",
    "wy_registry_at": "Returns one registry entry by index.",
    "wy_registry_get": "Returns one registry entry by id.",
    "wy_context_get_error": "Reads the structured context error.",
    "wy_context_clear_error": "Clears the context error state.",
    "wy_window_set_a11y_enabled": "Enables or disables the window accessibility bridge.",
    "wy_window_hit_test_chrome": "Hit-tests a point against the custom window chrome.",
    "wy_component_set": "Sets one component property.",
    "wy_component_get": "Reads one component property.",
    "wy_component_set_many": "Sets several component properties.",
    "wy_component_get_many": "Reads several component properties.",
    "wy_component_reset": "Resets one component property to its default.",
    "wy_component_subscribe": "Subscribes to a component event class and id.",
    "wy_component_unsubscribe": "Cancels a component event subscription.",
    "wy_component_invoke": "Invokes a component action.",
    "wy_component_query": "Queries component data.",
    "wy_component_set_parent": "Reparents a component within the scene.",
    "wy_component_notify_data": "Notifies a list that item data changed.",
    "wy_component_is_valid": "Reports whether a component handle is valid.",
    "wy_component_get_info": "Reads component identity and parent information.",
    "wy_component_set_a11y": "Sets component accessibility information.",
    "wy_component_get_a11y": "Reads component accessibility information.",
    "wy_animation_seek": "Seeks an animation to a time.",
    "wy_value_copy": "Copies one value with ownership handling.",
    "wy_value_release": "Releases owned value storage.",
    "wy_context_dump_font_provider": "Dumps the font-provider state.",
    "wy_context_dump_display_list": "Dumps the current display list.",
    "wy_context_dump_a11y": "Dumps the accessibility tree.",
    "wy_context_dump_events": "Dumps recorded input events.",
    "wy_window_dump_tree": "Dumps the window scene tree.",
    "wy_window_dump_display_list": "Dumps the window display list.",
    "wy_window_dump_a11y": "Dumps the window accessibility tree.",
    "wy_context_capture_bmp": "Captures the context frame to a BMP file.",
    "wy_window_capture": "Captures window pixels into an image.",
    "wy_window_capture_bmp": "Captures the window frame to a BMP file.",
    "wy_image_data": "Reads image pixel data, width, height and stride.",
    "wy_image_save_bmp": "Saves an image as a BMP file.",
    "wy_image_release": "Releases an image handle.",
    "wy_context_inject_pointer": "Injects a synthetic pointer event.",
    "wy_context_inject_pointer_ex": "Injects a pointer event with pointer type, ID and pressure.",
    "wy_context_inject_key": "Injects a synthetic key event.",
    "wy_context_inject_text": "Injects committed text input.",
    "wy_context_inject_text_editing": "Injects an IME editing event.",
    "wy_context_inject_text_candidates": "Injects IME candidate state.",
    "wy_context_inject_file_drop": "Injects a file-drop event.",
    "wy_context_clear_events": "Clears the recorded event stream.",
    "wy_context_get_debug_flags": "Returns the active debug flags.",
    "wy_text_caret_at": "Maps a text position to a caret position.",
    "wy_text_offset_at": "Maps a text point to a byte offset.",
    "wy_text_measure": "Measures UTF-8 text layout and font metrics.",
    "wy_font_default": "Returns the default font handle.",
    "wy_buffer_data": "Returns the buffer bytes and size.",
    "wy_context_a11y_action": "Dispatches an accessibility action to a node.",
    "wy_context_focus_next": "Moves focus to the next or previous node.",
    "wy_context_set_ime_area": "Sets the IME candidate area for a context.",
    "wy_context_clipboard_read_text": "Reads UTF-8 text from the clipboard.",
    "wy_context_clipboard_write_text": "Writes UTF-8 text to the clipboard.",
    "wy_context_hit_test": "Hit-tests a scene point and returns the node.",
    "wy_node_on_event": "Registers a callback for node events.",
    "wy_box_create": "Creates a box scene node.",
    "wy_image_node_create": "Creates an image scene node.",
    "wy_context_resize": "Resizes the context's logical viewport.",
    "wy_surface_resize": "Resizes the presentation surface.",
    "wy_window_resize": "Requests a new window client size.",
    "wy_context_run": "Runs the context event and frame loop.",
    "wy_context_commit": "Commits pending scene changes for one frame.",
    "wy_context_frame": "Advances one context frame.",
    "wy_context_present": "Presents the current context frame.",
    "wy_window_commit": "Commits pending window scene changes.",
    "wy_window_frame": "Advances one window frame.",
    "wy_window_present": "Presents the window frame.",
    "wy_window_set_parent": "Sets the parent window.",
}

SPECIAL_ZH = {
    "wy_version": "返回运行时版本整数。",
    "wy_context_create": "创建应用运行时上下文。",
    "wy_context_create_ex": "创建运行时并返回显式状态。",
    "wy_surface_create_ex": "创建表面并返回显式状态。",
    "wy_context_run": "运行上下文事件与帧循环。",
    "wy_context_commit": "提交当前帧。",
    "wy_context_frame": "推进一帧。",
    "wy_context_present": "呈现当前帧。",
    "wy_context_resize": "调整上下文逻辑视口尺寸。",
    "wy_surface_resize": "调整表面尺寸。",
    "wy_window_resize": "请求新的窗口客户区尺寸。",
    "wy_window_commit": "提交窗口当前帧。",
    "wy_window_frame": "推进窗口一帧。",
    "wy_window_present": "呈现窗口帧。",
    "wy_present": "呈现最近提交的帧。",
    "wy_window_restore": "将窗口从最小化或最大化状态还原。",
    "wy_window_maximize": "最大化窗口。",
    "wy_window_set_fullscreen": "设置窗口的全屏状态。",
    "wy_window_set_pinch_zoom": "设置窗口捏合缩放比例。",
    "wy_window_set_parent": "设置窗口的父窗口。",
    "wy_context_get_page_zoom": "获取当前页面缩放比例。",
    "wy_context_get_pinch_zoom": "获取当前捏合缩放比例。",
    "wy_context_should_quit": "检查上下文是否应退出。",
    "wy_context_last_error": "返回上下文最近错误信息。",
    "wy_context_root": "返回上下文场景根节点。",
    "wy_window_context": "返回拥有该窗口的上下文。",
    "wy_window_root": "返回窗口场景根节点。",
    "wy_window_needs_frame": "检查窗口是否需要新帧。",
    "wy_abi_query": "查询已链接的 ABI 标识。",
    "wy_abi_check": "检查 ABI 请求的兼容性。",
    "wy_abi_supports": "报告是否支持某个 ABI 特性位。",
    "wy_abi_build_id": "返回构建标识字符串。",
    "wy_abi_lock_hash": "返回公共 ABI 锁定哈希。",
    "wy_status_name": "返回状态码的稳定名称。",
    "wy_error_domain_name": "返回错误域名称。",
    "wy_registry_count": "返回注册表条目数量。",
    "wy_registry_at": "按索引返回注册表条目。",
    "wy_registry_get": "按 ID 返回注册表条目。",
    "wy_context_get_error": "读取上下文的结构化错误。",
    "wy_context_clear_error": "清除上下文错误状态。",
    "wy_window_set_a11y_enabled": "启用或禁用窗口无障碍桥。",
    "wy_window_hit_test_chrome": "对自定义窗口装饰执行命中测试。",
    "wy_component_set": "设置一个组件属性。",
    "wy_component_get": "读取一个组件属性。",
    "wy_component_set_many": "设置多个组件属性。",
    "wy_component_get_many": "读取多个组件属性。",
    "wy_component_reset": "将组件属性重置为默认值。",
    "wy_component_subscribe": "订阅组件事件类与事件 ID。",
    "wy_component_unsubscribe": "取消组件事件订阅。",
    "wy_component_invoke": "调用组件动作。",
    "wy_component_query": "查询组件数据。",
    "wy_component_set_parent": "调整组件在场景中的父节点。",
    "wy_component_notify_data": "通知列表条目数据已变化。",
    "wy_component_is_valid": "检查组件句柄是否有效。",
    "wy_component_get_info": "读取组件标识与父节点信息。",
    "wy_component_set_a11y": "设置组件无障碍信息。",
    "wy_component_get_a11y": "读取组件无障碍信息。",
    "wy_animation_seek": "将动画定位到指定时间。",
    "wy_value_copy": "复制值并处理所有权。",
    "wy_value_release": "释放值拥有的存储。",
    "wy_context_dump_font_provider": "转储字体提供器状态。",
    "wy_context_dump_display_list": "转储当前显示列表。",
    "wy_context_dump_a11y": "转储无障碍树。",
    "wy_context_dump_events": "转储已记录输入事件。",
    "wy_window_dump_tree": "转储窗口场景树。",
    "wy_window_dump_display_list": "转储窗口显示列表。",
    "wy_window_dump_a11y": "转储窗口无障碍树。",
    "wy_context_capture_bmp": "将上下文帧捕获为 BMP 文件。",
    "wy_window_capture": "将窗口像素捕获为图像。",
    "wy_window_capture_bmp": "将窗口帧捕获为 BMP 文件。",
    "wy_image_data": "读取图像像素数据、宽高与行跨度。",
    "wy_image_save_bmp": "将图像保存为 BMP 文件。",
    "wy_image_release": "释放图像句柄。",
    "wy_context_inject_pointer": "注入合成指针事件。",
    "wy_context_inject_pointer_ex": "注入带指针类型、ID 和压力的指针事件。",
    "wy_context_inject_key": "注入合成按键事件。",
    "wy_context_inject_text": "注入已提交文本输入。",
    "wy_context_inject_text_editing": "注入输入法编辑事件。",
    "wy_context_inject_text_candidates": "注入输入法候选状态。",
    "wy_context_inject_file_drop": "注入文件拖放事件。",
    "wy_context_clear_events": "清除已记录事件流。",
    "wy_context_get_debug_flags": "返回当前调试标志。",
    "wy_text_caret_at": "将文本位置映射为光标位置。",
    "wy_text_offset_at": "将文本坐标映射为字节偏移。",
    "wy_text_measure": "测量 UTF-8 文本的布局与字体度量。",
    "wy_font_default": "返回默认字体句柄。",
    "wy_buffer_data": "返回缓冲区字节与大小。",
    "wy_context_a11y_action": "向节点分发无障碍动作。",
    "wy_context_focus_next": "将焦点移动到下一个或上一个节点。",
    "wy_context_set_ime_area": "设置上下文的输入法候选区域。",
    "wy_context_clipboard_read_text": "从剪贴板读取 UTF-8 文本。",
    "wy_context_clipboard_write_text": "向剪贴板写入 UTF-8 文本。",
    "wy_context_hit_test": "对场景坐标执行命中测试并返回节点。",
    "wy_node_on_event": "注册节点事件回调。",
    "wy_box_create": "创建盒子场景节点。",
    "wy_image_node_create": "创建图像场景节点。",
    "wy_canvas_begin_path": "开始一条新路径。",
    "wy_canvas_move_to": "将路径移动到指定点。",
    "wy_canvas_line_to": "向路径添加直线到指定点。",
    "wy_canvas_quad_to": "向路径添加二次曲线到指定点。",
    "wy_canvas_cubic_to": "向路径添加三次曲线到指定点。",
    "wy_canvas_close": "闭合当前路径。",
    "wy_canvas_rect": "向路径添加矩形。",
    "wy_canvas_circle": "向路径添加圆形。",
    "wy_canvas_ellipse": "向路径添加椭圆。",
    "wy_canvas_fill": "使用当前路径填充。",
    "wy_canvas_fill_gradient": "使用渐变填充当前路径。",
    "wy_canvas_stroke": "使用当前路径描边。",
    "wy_canvas_clip": "使用当前路径裁剪。",
    "wy_canvas_save": "保存画布状态。",
    "wy_canvas_restore": "恢复画布状态。",
    "wy_canvas_draw_image": "绘制图像。",
    "wy_canvas_draw_image_nine": "绘制九宫格图像。",
    "wy_canvas_draw_text": "绘制文本。",
    "wy_window_open_file_dialog": "打开文件选择对话框。",
    "wy_window_save_file_dialog": "打开文件保存对话框。",
    "wy_window_show_message_dialog": "显示消息对话框。",
    "wy_window_show_system_menu": "显示系统窗口菜单。",
    "wy_window_begin_drag": "开始窗口拖动。",
    "wy_window_request_close": "请求关闭窗口。",
}

# Real bilingual summaries for the additive application-runtime tier and the
# diagnostics ABI 0.1.0 additions. These entries never fall back to generated
# placeholder text.
ABI_SUMMARIES = {
    "wy_context_wait_idle": (
        "Waits up to timeout_ms for native owner-thread events or other pending work. Returns "
        "WY_OK when an event arrives, the wait times out, or the context has no native window "
        "wait route.",
        "最多等待 timeout_ms 以接收所有者线程原生事件或其他待处理工作。事件到达、等待超时或上下文没有原生窗口等待路径时返回 WY_OK。",
    ),
    # Application runtime
    "wy_app_supports": (
        "Reports whether one application runtime feature bit is supported.",
        "报告是否支持某个应用运行时特性位。",
    ),
    "wy_app_config_init": (
        "Initializes an application runtime configuration with default values.",
        "以默认值初始化应用运行时配置。",
    ),
    "wy_app_create": (
        "Creates an owner-thread application runtime, optionally bound to an existing context.",
        "创建所有者线程应用运行时，可绑定到现有上下文。",
    ),
    "wy_app_destroy": (
        "Destroys the application runtime and releases all owned runtime state.",
        "销毁应用运行时并释放其拥有的全部状态。",
    ),
    "wy_app_context": (
        "Returns the borrowed GUI context associated with the runtime, or NULL.",
        "返回运行时关联的借用 GUI 上下文，未关联时返回 NULL。",
    ),
    "wy_app_store": (
        "Returns the runtime's root application state store.",
        "返回运行时的根应用状态存储。",
    ),
    "wy_app_get_info": (
        "Reads runtime counts, ABI identity and feature information.",
        "读取运行时计数、ABI 标识与特性信息。",
    ),
    "wy_app_get_error": (
        "Reads the runtime's structured last error.",
        "读取运行时结构化的最近错误。",
    ),
    "wy_app_clear_error": (
        "Clears the runtime's stored error state.",
        "清除运行时保存的错误状态。",
    ),
    "wy_app_request_frame": (
        "Requests another frame from the associated runtime context.",
        "向关联的运行时上下文请求新一帧。",
    ),
    "wy_app_post_task": (
        "Posts a task to the app's owner-thread queue and returns its handle.",
        "向应用所有者线程队列投递任务并返回任务句柄。",
    ),
    "wy_app_post_task_for_window": (
        "Posts a task owned by a registered runtime window.",
        "投递由已注册运行时窗口拥有的任务。",
    ),
    "wy_app_cancel_task": (
        "Cancels a queued task; a running task reports WY_ERR_BUSY.",
        "取消排队任务；运行中的任务返回 WY_ERR_BUSY。",
    ),
    "wy_app_pump_tasks": (
        "Runs up to max_tasks due owner-thread tasks and reports how many ran.",
        "运行最多 max_tasks 个到期的所有者线程任务并返回执行数量。",
    ),
    "wy_app_now_ns": (
        "Returns the current owner-thread monotonic clock value in nanoseconds.",
        "返回当前所有者线程单调时钟纳秒值。",
    ),
    "wy_app_set_clock": (
        "Installs or restores the owner-thread monotonic clock used by delayed tasks.",
        "安装或恢复延迟任务使用的所有者线程单调时钟。",
    ),
    "wy_app_post_task_after": (
        "Posts a delayed owner-thread task owned by the app, window or page scope.",
        "投递由应用、窗口或页面作用域拥有的延迟所有者线程任务。",
    ),
    "wy_app_post_task_for_page": (
        "Posts a task owned by a page; page teardown cancels queued page tasks.",
        "投递由页面拥有的任务；页面销毁时取消排队的页面任务。",
    ),
    "wy_app_window_register": (
        "Registers an application runtime window record with optional parent, modal and native association.",
        "注册应用运行时窗口记录，可选父窗口、模态标志与原生窗口关联。",
    ),
    "wy_app_window_unregister": (
        "Unregisters a runtime window and disposes its pages, tasks, slices and subscriptions.",
        "注销运行时窗口并清理其页面、任务、分片与订阅。",
    ),
    "wy_app_window_get_info": (
        "Reads runtime window state, parent, modal, counters and page stack information.",
        "读取运行时窗口状态、父窗口、模态、计数与页面栈信息。",
    ),
    "wy_app_window_count": (
        "Returns the number of registered runtime windows.",
        "返回已注册运行时窗口数量。",
    ),
    "wy_app_window_at": (
        "Returns the runtime window handle at an index.",
        "按索引返回运行时窗口句柄。",
    ),
    "wy_app_window_set_native": (
        "Attaches or detaches an application-owned native window from a runtime window.",
        "为运行时窗口附加或分离应用拥有的原生窗口。",
    ),
    "wy_app_window_set_parent": (
        "Reparents a runtime window and optionally updates its modal flag.",
        "更改运行时窗口父窗口并可选更新模态标志。",
    ),
    "wy_app_window_request_focus": (
        "Requests focus for a runtime window, forwarding to its native window when attached.",
        "请求聚焦运行时窗口，已关联原生窗口时转发到原生窗口。",
    ),
    "wy_app_window_request_close": (
        "Requests close for a runtime window, forwarding to its native window when attached.",
        "请求关闭运行时窗口，已关联原生窗口时转发到原生窗口。",
    ),
    "wy_app_window_cancel_close": (
        "Cancels a pending close request for a runtime window.",
        "取消运行时窗口待处理的关闭请求。",
    ),
    "wy_app_window_sync_native": (
        "Re-applies runtime parent and modal metadata to the associated native window idempotently.",
        "幂等地将运行时父窗口与模态元数据重新应用到关联原生窗口。",
    ),
    "wy_app_message_send": (
        "Queues a typed in-process message for one target runtime window or app scope.",
        "为一个目标运行时窗口或应用作用域排队一条类型化进程内消息。",
    ),
    "wy_app_message_broadcast": (
        "Queues a typed in-process broadcast for all matching live subscriptions.",
        "排队一条面向所有匹配活跃订阅的类型化进程内广播。",
    ),
    "wy_app_message_subscribe": (
        "Registers an ordinary in-process message subscription for the app or a window.",
        "为应用或窗口注册普通进程内消息订阅。",
    ),
    "wy_app_message_unsubscribe": (
        "Cancels an in-process message subscription.",
        "取消进程内消息订阅。",
    ),
    "wy_app_pump_messages": (
        "Delivers at most max_messages queued messages, requests and replies on the owner thread.",
        "在所有者线程最多投递 max_messages 个排队消息、请求与回复。",
    ),
    "wy_app_message_request": (
        "Queues an asynchronous request/reply message with a correlation handle.",
        "排队一条带关联句柄的异步请求/回复消息。",
    ),
    "wy_app_message_reply": (
        "Sends the single reply for a pending request.",
        "为待处理请求发送唯一一次回复。",
    ),
    "wy_app_message_cancel_request": (
        "Cancels a pending message request without invoking its reply callback.",
        "取消待处理消息请求且不触发回复回调。",
    ),
    "wy_app_message_subscribe_requests": (
        "Registers a request handler subscription separate from ordinary messages.",
        "注册独立于普通消息的请求处理器订阅。",
    ),
    "wy_store_slice_create": (
        "Creates a scoped AppStore slice from a schema descriptor.",
        "根据模式描述符创建带作用域的 AppStore 分片。",
    ),
    "wy_store_slice_destroy": (
        "Destroys one AppStore slice and its values.",
        "销毁一个 AppStore 分片及其值。",
    ),
    "wy_store_set": (
        "Writes a value into an AppStore slice field and notifies subscribers.",
        "向 AppStore 分片字段写入值并通知订阅者。",
    ),
    "wy_store_remove": (
        "Removes a key from an AppStore slice.",
        "从 AppStore 分片移除指定键。",
    ),
    "wy_store_get": (
        "Reads a value from an AppStore slice; the returned value must be released.",
        "从 AppStore 分片读取值；返回值必须释放。",
    ),
    "wy_store_contains": (
        "Reports whether a key is present in an AppStore slice.",
        "检查 AppStore 分片是否包含指定键。",
    ),
    "wy_store_transaction_begin": (
        "Begins an atomic AppStore transaction and returns its handle.",
        "开始原子 AppStore 事务并返回事务句柄。",
    ),
    "wy_store_transaction_commit": (
        "Commits an AppStore transaction and publishes its changes.",
        "提交 AppStore 事务并发布其变更。",
    ),
    "wy_store_transaction_rollback": (
        "Rolls back an AppStore transaction without publishing changes.",
        "回滚 AppStore 事务且不发布变更。",
    ),
    "wy_store_subscribe": (
        "Subscribes to changes of one AppStore slice key or wildcard.",
        "订阅 AppStore 分片单个键或通配符的变更。",
    ),
    "wy_store_unsubscribe": (
        "Cancels an AppStore slice subscription.",
        "取消 AppStore 分片订阅。",
    ),
    "wy_selector_create": (
        "Creates a lazy selector computed from one or more AppStore dependencies.",
        "创建一个或多个 AppStore 依赖驱动的惰性选择器。",
    ),
    "wy_selector_destroy": (
        "Destroys a selector and unregisters its dependencies.",
        "销毁选择器并取消其依赖注册。",
    ),
    "wy_selector_get": (
        "Evaluates and reads the current selector value.",
        "计算并读取选择器当前值。",
    ),
    "wy_selector_subscribe": (
        "Subscribes to changes of a selector value.",
        "订阅选择器值的变更。",
    ),
    "wy_selector_unsubscribe": (
        "Cancels a selector subscription.",
        "取消选择器订阅。",
    ),
    "wy_store_bind": (
        "Binds a store slice field or selector to a component property.",
        "将存储分片字段或选择器绑定到组件属性。",
    ),
    "wy_store_unbind": (
        "Removes a component property binding from the store.",
        "从存储中移除组件属性绑定。",
    ),
    # Application components, pages, routes and router
    "wy_app_component_def_register": (
        "Registers an immutable runtime component definition with props, state, slots and builder.",
        "注册不可变的运行时组件定义，包含属性、状态、插槽与构建器。",
    ),
    "wy_app_component_def_unregister": (
        "Unregisters a component definition when no instances remain.",
        "在无实例残留时注销组件定义。",
    ),
    "wy_app_component_create": (
        "Creates a component instance from a definition and mounts its builder root.",
        "由定义创建组件实例并挂载其构建器根节点。",
    ),
    "wy_app_component_destroy": (
        "Destroys a component instance, its root, slots, state, effects and keyed children.",
        "销毁组件实例及其根节点、插槽、状态、副作用与键控子实例。",
    ),
    "wy_app_component_set_props": (
        "Updates one or more component instance properties.",
        "更新组件实例的一个或多个属性。",
    ),
    "wy_app_component_get_prop": (
        "Reads one component instance property value.",
        "读取组件实例的单个属性值。",
    ),
    "wy_app_component_get_props": (
        "Reads multiple component instance properties into a caller buffer.",
        "将多个组件实例属性读取到调用方缓冲区。",
    ),
    "wy_app_component_set_key": (
        "Changes the stable sibling key of a component instance.",
        "更改组件实例的稳定同级键。",
    ),
    "wy_app_component_find": (
        "Finds a child component instance by key under a parent.",
        "在父实例下按键查找子组件实例。",
    ),
    "wy_app_component_get_state": (
        "Reads one local state value of a component instance.",
        "读取组件实例的一个本地状态值。",
    ),
    "wy_app_component_set_state": (
        "Sets one local state value and schedules dependent effects or rebuild.",
        "设置组件实例本地状态值并调度相关副作用或重建。",
    ),
    "wy_app_component_request_rebuild": (
        "Requests a rebuild of a component instance according to its update policy.",
        "按更新策略请求重建组件实例。",
    ),
    "wy_app_component_get_root": (
        "Returns the native component root owned by a component instance.",
        "返回组件实例拥有的原生组件根句柄。",
    ),
    "wy_app_component_slot_attach": (
        "Attaches a native component into a named component instance slot.",
        "将原生组件附加到组件实例的具名插槽。",
    ),
    "wy_app_component_slot_get": (
        "Reads the native component currently attached to a slot.",
        "读取当前附加到插槽的原生组件。",
    ),
    "wy_app_component_slot_detach": (
        "Detaches the native component from a component instance slot.",
        "从组件实例插槽分离原生组件。",
    ),
    "wy_app_component_effect_add": (
        "Adds a local-state-dependent effect to a component instance.",
        "向组件实例添加依赖本地状态的副作用。",
    ),
    "wy_app_component_effect_remove": (
        "Removes an effect from a component instance.",
        "从组件实例移除副作用。",
    ),
    "wy_app_component_run_effects": (
        "Runs due mount, update or cleanup effects for a component instance.",
        "运行组件实例到期的挂载、更新或清理副作用。",
    ),
    "wy_app_component_set_error_handler": (
        "Installs a component instance error callback.",
        "安装组件实例错误回调。",
    ),
    "wy_app_component_get_error": (
        "Reads the last structured error for a component instance.",
        "读取组件实例最近的结构化错误。",
    ),
    "wy_app_component_set_error_boundary": (
        "Configures a component error boundary with a fallback builder and retry cap.",
        "为组件配置带备用构建器与重试上限的错误边界。",
    ),
    "wy_app_component_retry": (
        "Retries the original build after a component error boundary fallback.",
        "组件错误边界备用构建后重试原始构建。",
    ),
    "wy_app_component_get_boundary_info": (
        "Reads component error-boundary status, retry count and origin.",
        "读取组件错误边界状态、重试次数与错误来源。",
    ),
    "wy_app_component_def_require_context": (
        "Declares required ancestor-scoped context keys for a component definition.",
        "为组件定义声明必需的祖先作用域上下文键。",
    ),
    "wy_app_component_set_context": (
        "Sets or updates a provider-local component context value.",
        "设置或更新提供者本地的组件上下文值。",
    ),
    "wy_app_component_get_context": (
        "Reads an inherited context value for a component instance.",
        "读取组件实例继承的上下文值。",
    ),
    "wy_app_component_reconcile_children": (
        "Reconciles a component's keyed child instances in one deterministic call.",
        "通过一次确定性调用协调组件的键控子实例集合。",
    ),
    "wy_app_route_register": (
        "Registers a route with path pattern, parameter schema, page operations and cache policy.",
        "注册包含路径模式、参数模式、页面操作与缓存策略的路由。",
    ),
    "wy_app_route_unregister": (
        "Unregisters a runtime route when no live page references it.",
        "在无活跃页面引用时注销运行时路由。",
    ),
    "wy_app_router_navigate": (
        "Navigates the app-level router to a registered route with parameters.",
        "使用参数将应用级路由器导航到已注册路由。",
    ),
    "wy_app_router_navigate_path": (
        "Navigates the app-level router by resolving a path expression.",
        "通过解析路径表达式导航应用级路由器。",
    ),
    "wy_app_router_replace": (
        "Replaces the current app-level route without growing history.",
        "替换当前应用级路由且不增加历史记录。",
    ),
    "wy_app_router_push_modal": (
        "Pushes a modal route onto the app-level modal stack.",
        "将模态路由压入应用级模态栈。",
    ),
    "wy_app_router_pop_modal": (
        "Pops the current app-level modal route.",
        "弹出当前应用级模态路由。",
    ),
    "wy_app_router_back": (
        "Navigates the app-level router back in history.",
        "在应用级路由器历史中后退。",
    ),
    "wy_app_router_forward": (
        "Navigates the app-level router forward in history.",
        "在应用级路由器历史中前进。",
    ),
    "wy_app_router_current": (
        "Reads the active app-level page and route handles.",
        "读取当前应用级页面与路由句柄。",
    ),
    "wy_app_router_stack_size": (
        "Returns the app-level navigation stack size.",
        "返回应用级导航栈长度。",
    ),
    "wy_app_router_stack_at": (
        "Reads a page and route at an app-level navigation stack index.",
        "按应用级导航栈索引读取页面与路由。",
    ),
    "wy_app_window_router_navigate": (
        "Navigates a runtime window's independent router to a registered route.",
        "将独立运行时窗口路由器导航到已注册路由。",
    ),
    "wy_app_window_router_navigate_path": (
        "Navigates a runtime window's router by resolving a path expression.",
        "通过解析路径表达式导航运行时窗口路由器。",
    ),
    "wy_app_window_router_replace": (
        "Replaces the current route in a runtime window's navigation stack.",
        "替换运行时窗口导航栈中的当前路由。",
    ),
    "wy_app_window_router_push_modal": (
        "Pushes a modal route onto a runtime window's modal stack.",
        "将模态路由压入运行时窗口模态栈。",
    ),
    "wy_app_window_router_pop_modal": (
        "Pops the current modal route from a runtime window's modal stack.",
        "从运行时窗口模态栈弹出当前模态路由。",
    ),
    "wy_app_window_router_back": (
        "Navigates a runtime window's router back in history.",
        "在运行时窗口路由器历史中后退。",
    ),
    "wy_app_window_router_forward": (
        "Navigates a runtime window's router forward in history.",
        "在运行时窗口路由器历史中前进。",
    ),
    "wy_app_window_router_current": (
        "Reads the active page and route for a runtime window.",
        "读取运行时窗口当前活动页面与路由。",
    ),
    "wy_app_window_router_stack_size": (
        "Returns the navigation stack size for a runtime window.",
        "返回运行时窗口导航栈长度。",
    ),
    "wy_app_window_router_stack_at": (
        "Reads a page and route at an index in a runtime window's stack.",
        "按运行时窗口栈索引读取页面与路由。",
    ),
    "wy_app_router_restore": (
        "Replaces the app-level navigation stack from validated entries and active index.",
        "根据已验证条目与活动索引恢复应用级导航栈。",
    ),
    "wy_app_window_router_restore": (
        "Replaces a runtime window's navigation stack from validated entries and active index.",
        "根据已验证条目与活动索引恢复运行时窗口导航栈。",
    ),
    "wy_app_page_get_root": (
        "Returns the native component root of an active page.",
        "返回活动页面的原生组件根句柄。",
    ),
    "wy_app_page_get_route": (
        "Returns the route handle of a page.",
        "返回页面对应的路由句柄。",
    ),
    "wy_app_page_get_param": (
        "Reads a typed parameter value from a page.",
        "读取页面的类型化参数值。",
    ),
    "wy_app_page_get_window": (
        "Returns the runtime window that owns a page.",
        "返回拥有该页面的运行时窗口。",
    ),
    "wy_app_route_set_loader": (
        "Registers an asynchronous page loader for a route.",
        "为路由注册异步页面加载器。",
    ),
    "wy_app_page_load_complete": (
        "Completes an in-flight page load with status and optional value.",
        "以状态和可选值完成进行中的页面加载。",
    ),
    "wy_app_page_load_retry": (
        "Starts a new load attempt for a page in the error state.",
        "为处于错误状态的页面开始新的加载尝试。",
    ),
    "wy_app_page_get_load_state": (
        "Reads the page loader state, attempt count, status and value.",
        "读取页面加载器状态、尝试次数、状态与值。",
    ),
    "wy_app_route_set_error_boundary": (
        "Configures a page error boundary with fallback builder and retry cap.",
        "为路由页面配置带备用构建器与重试上限的错误边界。",
    ),
    "wy_app_page_retry": (
        "Retries the original page build after an error boundary fallback.",
        "页面错误边界备用构建后重试原始页面构建。",
    ),
    "wy_app_page_get_boundary_info": (
        "Reads page error-boundary status, retry count and error origin.",
        "读取页面错误边界状态、重试次数与错误来源。",
    ),
    "wy_app_page_capture_view_state": (
        "Captures page focus and scroll offsets keyed by debug name or path.",
        "按调试名称或路径捕获页面焦点与滚动偏移。",
    ),
    "wy_app_page_restore_view_state": (
        "Restores captured page focus and scroll offsets to live components.",
        "将捕获的页面焦点与滚动偏移恢复到活动组件。",
    ),
    "wy_app_page_get_view_state": (
        "Reads the page's captured view-state summary.",
        "读取页面已捕获的视图状态摘要。",
    ),
    "wy_app_page_get_scroll_state": (
        "Reads one captured page scroll-state record by index.",
        "按索引读取一条已捕获的页面滚动状态记录。",
    ),
    # Diagnostics ABI 0.1.0 additions
    "wy_diagnostics_schema_version": (
        "Returns the diagnostics snapshot schema version.",
        "返回诊断快照模式版本。",
    ),
    "wy_diagnostics_info_json": (
        "Writes a JSON document describing diagnostics capabilities, categories, waits, limits and redaction policy.",
        "输出描述诊断能力、分类、等待条件、限制与脱敏策略的 JSON 文档。",
    ),
    "wy_context_snapshot_json": (
        "Writes one core diagnostics snapshot category as a bounded JSON document.",
        "将一个核心诊断快照分类写为有界 JSON 文档。",
    ),
    "wy_context_hit_test_json": (
        "Hit-tests a scene point through the core layout path and writes a JSON result without changing UI state.",
        "通过核心布局路径对场景坐标执行命中测试并输出 JSON 结果，不改变界面状态。",
    ),
    "wy_app_snapshot_json": (
        "Writes one application-runtime diagnostics snapshot category as bounded JSON.",
        "将一个应用运行时诊断快照分类写为有界 JSON。",
    ),
    "wy_app_snapshot_json_ex": (
        "Writes a runtime snapshot with explicit flags, including optional strict redaction.",
        "使用显式标志（包括可选严格脱敏）写出运行时快照。",
    ),
    "wy_context_automation_query_json": (
        "Queries components by semantic automation id, role or name and returns matching nodes as JSON.",
        "按语义自动化 ID、角色或名称查询组件，并以 JSON 返回匹配节点。",
    ),
    "wy_context_automation_invoke_json": (
        "Invokes a WY_ACTION_* action on an automation target through the normal component action path.",
        "通过正常组件动作路径对自动化目标执行 WY_ACTION_* 动作。",
    ),
    "wy_context_wait_for": (
        "Drives commits and pumps until a diagnostics wait condition settles or the timeout expires.",
        "驱动提交与泵送直到诊断等待条件满足或超时。",
    ),
    "wy_app_wait_for": (
        "Drives owner-thread app work until a wait condition or predicate is satisfied or the timeout expires.",
        "驱动所有者线程的应用工作直到等待条件或谓词满足或超时。",
    ),
    "wy_context_debug_command_json": (
        "Executes one versioned debug control JSON command and returns one JSON response document.",
        "执行一条版本化调试控制 JSON 命令并返回单个 JSON 响应文档。",
    ),
    "wy_app_debug_command_json": (
        "Executes a versioned debug control command rooted at an application runtime and returns one JSON response.",
        "以应用运行时为根执行版本化调试控制命令并返回单个 JSON 响应。",
    ),
    "wy_context_replay_jsonl": (
        "Replays a JSONL stream of legacy input events and deterministic frame, commit and control records.",
        "回放由旧版输入事件与确定性帧、提交和控制记录组成的 JSONL 流。",
    ),
    "wy_diagnostics_diff_json": (
        "Computes a deterministic bounded JSON diff between two complete JSON documents.",
        "计算两个完整 JSON 文档之间确定性的有界 JSON 差异。",
    ),
    "wy_image_diff_json": (
        "Compares two RGBA captures within a per-channel tolerance and returns a JSON diff report.",
        "在逐通道容差内比较两幅 RGBA 捕获图像并返回 JSON 差异报告。",
    ),
    "wy_diagnostics_bmp_diff_json": (
        "Compares two uncompressed 24/32-bit BMP capture files and returns a JSON diff report.",
        "比较两个未压缩 24/32 位 BMP 捕获文件并返回 JSON 差异报告。",
    ),
    "wy_diagnostics_stack_json": (
        "Writes the calling thread's native stack as bounded module-relative frames in JSON.",
        "将调用线程的原生调用栈写为 JSON 中有界的模块相对栈帧。",
    ),
    "wy_diagnostics_error_context_json": (
        "Writes structured last-error context with stable IDs, environment and native stack frames as JSON.",
        "将最近错误的结构化上下文（稳定 ID、环境与原生栈帧）写为 JSON。",
    ),
    "wy_diagnostics_bundle_write": (
        "Writes a bounded redacted diagnostics bundle and returns its manifest JSON.",
        "写入有界脱敏诊断包并返回其清单 JSON。",
    ),
    "wy_diagnostics_set_redaction_mode": (
        "Sets the context-wide live redaction mode to default or strict.",
        "将上下文范围的实时脱敏模式设为默认或严格。",
    ),
    "wy_diagnostics_get_redaction_mode": (
        "Reads the context-wide live redaction mode.",
        "读取上下文范围的实时脱敏模式。",
    ),
    "wy_diagnostics_set_value_sensitivity": (
        "Marks a runtime store, selector, binding or component value as secret for diagnostics redaction.",
        "将运行时存储、选择器、绑定或组件值标记为敏感值，供诊断自动脱敏。",
    ),
    "wy_diagnostics_install_crash_handler": (
        "Installs the opt-in process-wide crash handler that writes bounded redacted crash.json into a directory.",
        "安装可选的进程级崩溃处理器，将有界脱敏的 crash.json 写入指定目录。",
    ),
    "wy_diagnostics_uninstall_crash_handler": (
        "Uninstalls the process-wide diagnostics crash handler.",
        "卸载进程级诊断崩溃处理器。",
    ),
    "wy_diagnostics_crash_context_json": (
        "Formats native crash context as a bounded redacted JSON document.",
        "将原生崩溃上下文格式化为有界脱敏 JSON 文档。",
    ),
    "wy_context_dump_tree_ex": (
        "Dumps the scene tree with optional pretty printing, concise summary mode and node/name/kind filters.",
        "按可选的格式化、简洁摘要模式以及节点/名称/类型过滤条件转储场景树。",
    ),
    "wy_window_dump_tree_ex": (
        "Dumps the window scene tree with the same formatting and filter options as the context dump.",
        "使用与上下文转储相同的格式化和过滤选项转储窗口场景树。",
    ),
    "wy_context_inject_pointer_ex": (
        "Injects a synthetic pointer event with pointer type, multi-pointer ID and pressure.",
        "注入带指针类型、多指针 ID 和压力的合成指针事件。",
    ),
}

NEW_DIAGNOSTICS_EXPORTS = frozenset(
    {
        "wy_diagnostics_schema_version",
        "wy_diagnostics_info_json",
        "wy_context_snapshot_json",
        "wy_context_hit_test_json",
        "wy_app_snapshot_json",
        "wy_app_snapshot_json_ex",
        "wy_context_automation_query_json",
        "wy_context_automation_invoke_json",
        "wy_context_wait_for",
        "wy_app_wait_for",
        "wy_context_debug_command_json",
        "wy_app_debug_command_json",
        "wy_context_replay_jsonl",
        "wy_diagnostics_diff_json",
        "wy_image_diff_json",
        "wy_diagnostics_bmp_diff_json",
        "wy_diagnostics_stack_json",
        "wy_diagnostics_error_context_json",
        "wy_diagnostics_bundle_write",
        "wy_diagnostics_set_redaction_mode",
        "wy_diagnostics_get_redaction_mode",
        "wy_diagnostics_set_value_sensitivity",
        "wy_diagnostics_install_crash_handler",
        "wy_diagnostics_uninstall_crash_handler",
        "wy_diagnostics_crash_context_json",
        "wy_context_dump_tree_ex",
        "wy_window_dump_tree_ex",
        "wy_context_inject_pointer_ex",
    }
)

# These additive C ABI exports are genuine capability probes that can run as
# native Text/Button components without demo-local hosting or drawing.
ABI_DEMO_IDS = frozenset(
    {
        "wy_app_supports",
        "wy_diagnostics_schema_version",
    }
)

VERBS_EN = {
    "创建": "Creates", "销毁": "Destroys", "初始化": "Initializes", "获取": "Returns",
    "设置": "Sets", "查询": "Queries", "显示": "Shows", "隐藏": "Hides",
    "调整": "Resizes", "最小化": "Minimizes", "还原": "Restores", "最大化": "Maximizes",
    "聚焦": "Focuses", "置顶": "Raises", "打开": "Opens", "保存": "Saves",
    "轮询": "Polls", "泵送": "Pumps", "呈现": "Presents", "提交": "Commits",
    "请求": "Requests", "等待": "Waits", "读取": "Reads", "写入": "Writes",
    "加载": "Loads", "释放": "Releases", "附加": "Attaches", "分离": "Detaches",
    "转储": "Dumps", "捕获": "Captures", "注入": "Injects", "回放": "Replays",
    "清除": "Clears", "开始": "Begins", "结束": "Ends", "移动": "Moves",
    "连线": "Adds a line", "添加二次曲线": "Adds a quadratic curve",
    "添加三次曲线": "Adds a cubic curve", "闭合": "Closes", "添加矩形": "Adds a rectangle",
    "添加圆形": "Adds a circle", "添加椭圆": "Adds an ellipse", "填充": "Fills",
    "描边": "Strokes", "裁剪": "Clips", "平移": "Translates", "缩放": "Scales",
    "旋转": "Rotates", "设置混合模式": "Sets blend mode", "设置模糊": "Sets blur",
    "设置阴影": "Sets shadow", "绘制": "Draws", "复制": "Copies", "通知": "Notifies",
    "报告支持": "Reports support for", "检查": "Checks", "检查是否": "Reports whether",
    "返回数量": "Returns the count", "返回指定项": "Returns the entry", "重置": "Resets",
    "订阅": "Subscribes to", "取消订阅": "Unsubscribes from", "调用": "Invokes",
    "定位": "Seeks", "播放": "Plays", "暂停": "Pauses", "停止": "Stops",
    "返回默认": "Returns the default", "连接": "Concatenates", "命中测试": "Hit-tests",
    "检查是否需要": "Reports whether the", "检查是否应": "Reports whether the",
    "推进": "Advances", "运行": "Runs",
}


def english_hint(name: str) -> str:
    if name in SPECIAL_EN:
        return SPECIAL_EN[name]
    tokens = name[3:].split("_")
    module = tokens[0] if tokens[0] in MODULES_ZH else ""
    verb_index = next((index for index, token in enumerate(tokens) if token in VERBS_ZH), None)
    if verb_index is None:
        return "Handles " + " ".join(tokens) + "."
    verb = VERBS_EN.get(VERBS_ZH[tokens[verb_index]], "Handles")
    object_tokens = tokens[verb_index + 1:]
    if not object_tokens:
        object_tokens = [token for token in tokens[:verb_index] if token != module]
    object_text = " ".join(token for token in object_tokens if token not in {"to", "bmp"})
    prefix = module + " " if module and module not in object_tokens else ""
    if object_text:
        return f"{verb} {prefix}{object_text}."
    return f"{verb} the {module or 'operation'}."


def chinese_hint(name: str) -> str:
    if name in SPECIAL_ZH:
        return SPECIAL_ZH[name]
    tokens = name[3:].split("_")
    module = tokens[0] if tokens[0] in MODULES_ZH else ""
    verb_index = next((index for index, token in enumerate(tokens) if token in VERBS_ZH), None)
    if verb_index is None:
        return "处理" + "".join(TOKENS_ZH.get(token, token) for token in tokens) + "。"
    verb = VERBS_ZH[tokens[verb_index]]
    if tokens[verb_index] == "resize":
        return f"调整{MODULES_ZH.get(module, '')}尺寸。"
    object_tokens = tokens[verb_index + 1:]
    if not object_tokens:
        object_tokens = [token for token in tokens[:verb_index] if token != module]
    key = "_".join(object_tokens)
    object_text = PHRASES_ZH.get(key) or "".join(
        TOKENS_ZH.get(token, token) for token in object_tokens
    )
    module_text = MODULES_ZH.get(module, "")
    prefix = module_text if module in MODULE_PREFIX and module_text not in object_text else ""
    if object_text:
        return f"{verb}{prefix}{object_text}。"
    return f"{verb}{module_text or '操作'}。"



# Curated public C++ client / UI declarations. API strings list the public
# constructor/method surface; inherited Element methods are documented on the
# Element entry instead of being repeated on every component page.
CLASSES = [
    # C++ Client · Values
    dict(id="wenyi::client::Config", cat="C++ Client · Values", display="Config",
         en="Configuration passed to Context::create: size, renderer, present mode, threading and font/platform selection.",
         zh="传给 Context::create 的配置：尺寸、渲染器、呈现模式、线程以及字体/平台选择。",
         api=["int width, height", "bool headless", "wy_renderer renderer",
              "int32_t present_mode", "bool allow_software_fallback", "float content_scale",
              "uint32_t max_fps, raster_threads", "uint8_t max_frames_in_flight",
              "std::string gpu_driver, font_dir, platform_id, backend_id",
              "int32_t output_color_space"]),
    dict(id="wenyi::client::AbiInfo", cat="C++ Client · Values", display="AbiInfo",
         en="Decoded ABI identity: version, feature level, capability words and build/lock identifiers.",
         zh="解码后的 ABI 标识：版本、特性级别、能力字以及构建/锁定标识。",
         api=["uint32_t major, minor, revision, feature_level", "uint64_t capabilities[4]",
              "std::string build_id, lock_hash"]),
    dict(id="wenyi::client::Color", cat="C++ Client · Values", display="Color",
         en="RGBA color value used by styles and canvas. Components use their own defaults.",
         zh="样式和画布使用的 RGBA 颜色值。组件使用各自的默认值。",
         api=["Color()", "Color(r, g, b, a = 255)", "static rgb(0xRRGGBB, alpha)",
              "static rgba(0xRRGGBBAA)", "static from_wy(wy_color)", "to_wy()",
              "with_alpha(alpha)", "mix(other, amount)", "operator==, operator!="]),
    dict(id="wenyi::client::Length", cat="C++ Client · Values", display="Length",
         en="Typed layout length: auto, logical pixels or percentage.",
         zh="类型化布局长度：auto、逻辑像素或百分比。",
         api=["Length()", "Length(kind, value)", "static auto_value()", "static px(pixels)",
              "static percent(value)", "to_wy()", "kind()", "value()"]),
    dict(id="wenyi::client::Align", cat="C++ Client · Values", display="Align",
         en="Cross-axis alignment enum for row/column layout.",
         zh="行/列布局的交叉轴对齐枚举。",
         api=["kStart", "kCenter", "kEnd", "kStretch", "kAuto"]),
    dict(id="wenyi::client::Justify", cat="C++ Client · Values", display="Justify",
         en="Main-axis distribution enum for row/column layout.",
         zh="行/列布局的主轴分布枚举。",
         api=["kStart", "kCenter", "kEnd", "kSpaceBetween", "kSpaceAround"]),
    dict(id="wenyi::client::Display", cat="C++ Client · Values", display="Display",
         en="Display mode enum: block, row, column or none.",
         zh="显示模式枚举：block、row、column 或 none。",
         api=["kBlock", "kRow", "kColumn", "kNone"]),
    dict(id="wenyi::client::Overflow", cat="C++ Client · Values", display="Overflow",
         en="Overflow policy enum: visible, hidden or scroll.",
         zh="溢出策略枚举：visible、hidden 或 scroll。",
         api=["kVisible", "kHidden", "kScroll"]),
    dict(id="wenyi::client::Cursor", cat="C++ Client · Values", display="Cursor",
         en="Pointer cursor shape enum for interactive elements.",
         zh="交互元素使用的指针光标形状枚举。",
         api=["kAuto", "kArrow", "kIbeam", "kHand", "kCrosshair", "kResizeHorizontal",
              "kResizeVertical", "kMove", "kNotAllowed", "kHidden"]),
    dict(id="wenyi::client::TextAlign", cat="C++ Client · Values", display="TextAlign",
         en="Horizontal text alignment enum.",
         zh="水平文本对齐枚举。",
         api=["kStart", "kCenter", "kEnd"]),
    dict(id="wenyi::client::FontStyle", cat="C++ Client · Values", display="FontStyle",
         en="Requested font slant for family/weight face selection.",
         zh="用于字体家族/字重选择的字体倾斜样式。",
         api=["kNormal", "kItalic", "kOblique"]),
    dict(id="wenyi::client::A11yRole", cat="C++ Client · Values", display="A11yRole",
         en="Accessibility role published by components.",
         zh="组件发布的无障碍角色。",
         api=["kNone", "kGeneric", "kButton", "kCheckbox", "kRadio", "kSwitch",
              "kTextInput", "kSlider", "kList", "kListItem", "kDialog", "kTooltip",
              "kStatus", "kProgress", "kLabel", "kMenu", "kMenuItem"]),
    dict(id="wenyi::client::Style", cat="C++ Client · Values", display="Style",
         en="Typed box-model style: display, size, flex, padding, border, background, transform and state variants.",
         zh="类型化盒模型样式：显示、尺寸、弹性、内边距、边框、背景、变换与状态变体。",
         api=["display(), position(), overflow()", "width(), height(), min/max_width(), min/max_height()",
              "width_percent(), height_percent(), fill_width()", "padding(), margin(), border(), radius()",
              "gap(), flex_grow(), flex_shrink(), flex_basis(), flex()",
              "align_items(), align_self(), justify_content()", "background(), border_color(), opacity()",
              "border_color_top(), border_color_right(), border_color_bottom(), border_color_left()",
              "translate(), transform(), absolute(), relative()", "left(), top(), right(), bottom()",
              "z_index(), cursor(), wy()", "ambient_shadow()",
              "transition()", "transition_delay()", "transition_ignore_reduced_motion()"]),
    dict(id="wenyi::client::TextStyle", cat="C++ Client · Values", display="TextStyle",
         en="Text style: size, line height, color, alignment, wrapping and family/weight face selection.",
         zh="文本样式：字号、行高、颜色、对齐、换行以及字体家族/字重选择。",
         api=["size(), line_height(), color()", "align(), wrap()", "family(), weight(), style()",
              "wy()"]),
    dict(id="wenyi::client::Status", cat="C++ Client · Values", display="Status",
         en="Status code wrapper. Result-returning client calls carry this value.",
         zh="状态码封装。返回 Result 的客户端调用会携带此值。",
         api=["Status()", "Status(wy_status)", "ok()", "operator bool", "code()", "is(code)",
              "operator==, operator!="]),
    dict(id="wenyi::client::Error", cat="C++ Client · Values", display="Error",
         en="Structured last-error snapshot: status, domain, message, operation and severity.",
         zh="结构化最近错误快照：状态、域、消息、操作与严重级别。",
         api=["Status status", "int32_t domain, code, severity", "uint64_t detail",
              "std::string message, operation, status_text", "ok()"]),
    dict(id="wenyi::client::Result", cat="C++ Client · Values", display="Result",
         en="Move-only success/failure value used by every fallible client call.",
         zh="每个可能失败的客户端调用使用的只移成功/失败值。",
         api=["Result(T)", "Result(Status)", "Result(Status, Error)", "ok()", "operator bool",
              "status()", "value()", "operator*, operator->", "error()", "value_or(fallback)"]),
    dict(id="wenyi::client::WindowOptions", cat="C++ Client · Values", display="WindowOptions",
         en="Native window description: title, size, DPI, visibility, fullscreen, chrome and present mode.",
         zh="原生窗口描述：标题、尺寸、DPI、可见性、全屏、窗口装饰与呈现模式。",
         api=["std::string title", "int width, height", "bool resizable, high_dpi, hidden",
              "bool fullscreen, centered, fit_to_work_area, maximized, custom_chrome",
              "int32_t present_mode"]),
    dict(id="wenyi::client::WindowEvent", cat="C++ Client · Values", display="WindowEvent",
         en="Window lifecycle/DPI event values delivered by the client loop.",
         zh="客户端循环投递的窗口生命周期/DPI 事件值。",
         api=["int32_t type, width, height", "float scale", "double timestamp", "none()",
              "quit()", "resized()"]),
    # C++ Client · Runtime
    dict(id="wenyi::client::Context", cat="C++ Client · Runtime", display="Context",
         en="RAII owner of a wenyi runtime. Use one per application; borrow a window context instead of creating a second.",
         zh="wenyi 运行时的 RAII 所有者。每个应用使用一个；需要窗口上下文时借用，不要重复创建。",
         api=["static create(Config)", "static borrow(wy_context*)", "native_handle()", "error()",
              "owner_thread()", "is_owner_thread()", "request_frame()", "request_quit()",
              "should_quit()", "commit(flags)", "frame(dt)", "present()", "pump_posted()",
              "has_pending_posts()", "post(task)", "wait_idle(timeout_ms)", "resize(w, h, scale)",
              "root()",
              "version()", "abi()"]),
    dict(id="wenyi::client::Scene", cat="C++ Client · Runtime", display="Scene",
         en="Thin facade over a scene root for root style, focus and typed root event subscriptions.",
         zh="场景根上的轻量门面，用于根样式、焦点与类型化根事件订阅。",
         api=["static from_handle(Context&, wy_component)", "static context_root(Context&)",
              "valid()", "handle()", "context()", "set_style(Style)", "focus(bool)",
              "on_pointer(), on_key(), on_wheel()", "on_text(), on_ime(), on_focus()",
              "on_drag(), on_gesture()", "on_a11y_action()", "on_animation_completed()"]),
    dict(id="wenyi::client::Window", cat="C++ Client · Runtime", display="Window",
         en="RAII native window wrapper. The composable ui::Window adds the component UI layer.",
         zh="原生窗口 RAII 封装。可组合的 ui::Window 在其上增加组件 UI 层。",
         api=["static create(Context&, WindowOptions)", "valid()", "native_handle()", "context()",
              "show(bool)", "set_title(string_view)", "resize(w, h)", "minimize()", "restore()",
              "maximize()", "set_fullscreen(bool)", "set_cursor(shape)",
              "set_pointer_capture(bool)", "metrics()", "root()", "commit(flags)",
              "present()", "request_frame()", "pump_events(callback)", "capture_bmp(path)",
              "dump_tree()", "dump_display_list()", "dump_a11y()"]),
    dict(id="wenyi::client::Component", cat="C++ Client · Runtime", display="Component",
         en="RAII or non-owning handle to one public component, with typed property, style, event, action and query helpers.",
         zh="单个公共组件的 RAII 或非拥有句柄，提供类型化属性、样式、事件、动作与查询辅助。",
         api=["static view(Context&, wy_component)", "static create(Context&, desc, owning)",
              "static create_generic(Context&, parent, Style)", "static create_canvas(...)",
              "valid()", "handle()", "info()", "layout()", "slots()", "set_parent(handle)",
              "set_style(Style)", "style()", "set_state_style(state, Style)",
              "set_text_style(TextStyle)", "set_a11y(...)", "a11y_relations()",
              "set_a11y_labelled_by(target), set_a11y_described_by(target)",
              "set_a11y_controls(target), set_a11y_owns(target), set_a11y_active_descendant(target)",
              "set_description(text), set_invalid(bool), set_required(bool)",
              "set_bool/str/i64/u64/f64/handle/color()", "get_bool/str/i64/u64/f64/handle/color()",
              "set_many(props)", "get_many(props)", "reset(prop)",
              "subscribe(class_mask, event_id, cb)", "on_pointer/on_key/on_wheel()",
              "on_text/on_ime/on_focus()", "on_activated()", "on_a11y_action()",
              "invoke(action, args)", "invoke_str/i64/f64/handle()", "query(...)",
              "slot_attach(slot_id, child, name), slot_detach(slot_id), slot_clear()",
              "attach_trigger(trigger), detach_trigger(), trigger()",
              "composite_state(), composite_item(index)", "composite_set_active(index, focus)",
              "composite_home(), composite_end(), composite_page_up(), composite_page_down()",
              "composite_typeahead(text), composite_select(index, mode)",
              "composite_select_all(), composite_clear_selection()",
              "presence_state(), presence_show(), presence_hide()",
              "on_composite_active_changed(callback), on_composite_selection_changed(callback)",
              "on_presence_phase_changed(callback), on_presence_enter_completed(callback)",
              "on_presence_exit_completed(callback), on_slot_changed(callback)",
              "on_invalid_changed(callback)", "set_data_provider(provider)", "notify_data(start, count)",
              "destroy()"]),
    dict(id="wenyi::client::Subscription", cat="C++ Client · Runtime", display="Subscription",
         en="Move-only event subscription that unsubscribes on destruction and is safe when the target dies first.",
         zh="只移事件订阅，在析构时取消订阅；目标先销毁时也安全。",
         api=["Subscription()", "active()", "handle()", "target()", "reset()", "release()"]),
    dict(id="wenyi::client::ComponentInfo", cat="C++ Client · Runtime", display="ComponentInfo",
         en="Component identity snapshot: type, node kind, parent, window, stable id and child count.",
         zh="组件标识快照：类型、节点种类、父节点、窗口、稳定 id 与子节点数量。",
         api=["uint32_t type_id, node_kind, flags, state", "wy_component parent",
              "wy_window* window", "uint64_t stable_id", "uint32_t child_count, index"]),
    dict(id="wenyi::client::SlotInfo", cat="C++ Client · Runtime", display="SlotInfo",
         en="Named slot record returned by Component::slots().",
         zh="Component::slots() 返回的具名插槽记录。",
         api=["uint32_t id", "std::string name", "wy_component child"]),
    dict(id="wenyi::client::Canvas", cat="C++ Client · Runtime", display="Canvas",
         en="RAII canvas drawing scope and immediate 2D command wrapper over the Canvas ABI. Use for custom painting, not UI layout.",
         zh="RAII 画布绘制作用域与 Canvas ABI 的 2D 命令封装。用于自定义绘制，不用于 UI 布局。",
         api=["static begin(Context&, const Component&)", "ok()", "native_handle()", "end()",
              "begin_path()", "move_to(), line_to()", "quad_to(), cubic_to()", "close()",
              "rect(), circle(), ellipse()", "fill(), fill_gradient(), stroke()", "save(), restore()",
              "translate(), scale(), rotate()", "concat_transform()", "set_opacity(), set_blend()",
              "set_blur(), set_shadow()", "clip()", "draw_image(), draw_image_nine()", "draw_text()"],
         demo=True),
    # C++ Client · Events
    dict(id="wenyi::client::EventPhase", cat="C++ Client · Events", display="EventPhase",
         en="Capture or target/bubble phase reported on component events.",
         zh="组件事件报告的捕获或目标/冒泡阶段。",
         api=["kCapture", "kTarget", "kBubble"]),
    dict(id="wenyi::client::ComponentEvent", cat="C++ Client · Events", display="ComponentEvent",
         en="Base typed component event: ids, target, phase, payload and raw-input flag.",
         zh="类型化组件事件基类：id、目标、阶段、负载与原始输入标志。",
         api=["uint32_t event_class, event_id", "wy_component target, current_target",
              "EventPhase phase", "wy_value payload", "bool raw_input", "capture_phase()",
              "target_phase()", "bubble_phase()", "from(wy_component_event)"]),
    dict(id="wenyi::client::PointerEvent", cat="C++ Client · Events", display="PointerEvent",
         en="Pointer down/move/up/cancel/enter/leave event with position, buttons and pointer id.",
         zh="指针按下/移动/抬起/取消/进入/离开事件，包含位置、按钮与指针 id。",
         api=["float x, y", "int32_t button, buttons, pointer_id", "int32_t pointer_type",
              "bool primary()", "from(...)"]),
    dict(id="wenyi::client::WheelEvent", cat="C++ Client · Events", display="WheelEvent",
         en="Wheel scroll delta event delivered to a component or scene root.",
         zh="投递给组件或场景根的滚轮滚动增量事件。",
         api=["float x, y", "float delta_x, delta_y", "uint32_t modifiers"]),
    dict(id="wenyi::client::KeyInputEvent", cat="C++ Client · Events", display="KeyInputEvent",
         en="Raw key down/up event with key code and modifiers.",
         zh="带键码与修饰键的原始按键按下/抬起事件。",
         api=["int32_t key", "bool repeat", "bool ctrl(), shift(), alt(), meta()"]),
    dict(id="wenyi::client::TextEvent", cat="C++ Client · Events", display="TextEvent",
         en="Committed text input event (UTF-8) from a focused editor.",
         zh="来自聚焦编辑器的已提交文本输入事件（UTF-8）。",
         api=["std::string text", "from(...)"]),
    dict(id="wenyi::client::ImeEvent", cat="C++ Client · Events", display="ImeEvent",
         en="IME composition/commit event with text, selection and candidate state.",
         zh="带文本、选区与候选状态的 IME 组合/提交事件。",
         api=["std::string text", "int32_t selection_start, selection_end", "bool commit",
              "std::vector<std::string> candidates"]),
    dict(id="wenyi::client::FocusEvent", cat="C++ Client · Events", display="FocusEvent",
         en="Focus/blur event for a component.",
         zh="组件的聚焦/失焦事件。",
         api=["bool focused", "from(...)"]),
    dict(id="wenyi::client::DragEvent", cat="C++ Client · Events", display="DragEvent",
         en="Drag-and-drop enter/over/leave/drop event with payload and position.",
         zh="拖放进入/悬停/离开/放下事件，包含负载与位置。",
         api=["float x, y", "std::string text", "std::vector<std::string> paths"]),
    dict(id="wenyi::client::GestureEvent", cat="C++ Client · Events", display="GestureEvent",
         en="Pinch/pan gesture event with scale, translation and phase.",
         zh="带缩放、平移与阶段的手势事件。",
         api=["float scale, translation_x, translation_y", "int32_t phase"]),
    dict(id="wenyi::client::A11yEvent", cat="C++ Client · Events", display="A11yEvent",
         en="Accessibility action request for a component.",
         zh="组件的无障碍动作请求。",
         api=["int32_t action", "float value", "from(...)"]),
    dict(id="wenyi::client::AnimationCompletedEvent", cat="C++ Client · Events", display="AnimationCompletedEvent",
         en="Notification that a component animation reached its end.",
         zh="组件动画到达终点的通知。",
         api=["uint32_t animation_id", "bool canceled"]),
    # C++ Client · Helpers
    dict(id="wenyi::client::abi_info", cat="C++ Client · Helpers", display="abi_info()",
         en="Reads and decodes the linked ABI identity.", zh="读取并解码已链接的 ABI 标识。",
         api=["Result<AbiInfo> abi_info()"]),
    dict(id="wenyi::client::abi_supports", cat="C++ Client · Helpers", display="abi_supports()",
         en="Tests one ABI feature bit.", zh="测试一个 ABI 特性位。",
         api=["bool abi_supports(uint64_t feature_bit)"]),
    dict(id="wenyi::client::status_name", cat="C++ Client · Helpers", display="status_name()",
         en="Returns the stable human-readable name of a status code.", zh="返回状态码的稳定可读名称。",
         api=["std::string status_name(wy_status)", "std::string status_name(Status)"]),
    dict(id="wenyi::client::success", cat="C++ Client · Helpers", display="success()",
         en="Builds a successful Result<void>.", zh="构造成功的 Result<void>。",
         api=["Result<void> success()"]),
    dict(id="wenyi::client::failure", cat="C++ Client · Helpers", display="failure()",
         en="Builds a failed Result<void> from a status.", zh="从状态构造失败的 Result<void>。",
         api=["Result<void> failure(Status)"]),
    dict(id="wenyi::client::view", cat="C++ Client · Helpers", display="view()",
         en="Views a borrowed C string as a string_view.", zh="将借用的 C 字符串视为 string_view。",
         api=["std::string_view view(wy_str)"]),
    dict(id="wenyi::client::to_string", cat="C++ Client · Helpers", display="to_string()",
         en="Copies a borrowed C string into std::string.", zh="将借用的 C 字符串复制为 std::string。",
         api=["std::string to_string(wy_str)"]),
    dict(id="wenyi::client::borrowed", cat="C++ Client · Helpers", display="borrowed()",
         en="Creates a borrowed wy_str over caller-owned bytes.", zh="在调用方拥有的字节上创建借用的 wy_str。",
         api=["wy_str borrowed(std::string_view)"]),
    dict(id="wenyi::client::literal", cat="C++ Client · Helpers", display="literal()",
         en="Creates a static wy_str for a literal or stable buffer.", zh="为字面量或稳定缓冲区创建静态 wy_str。",
         api=["wy_str literal(std::string_view)"]),
    dict(id="wenyi::client::px", cat="C++ Client · Helpers", display="px()",
         en="Creates a pixel Length.", zh="创建像素 Length。", api=["Length px(float)"]),
    dict(id="wenyi::client::percent", cat="C++ Client · Helpers", display="percent()",
         en="Creates a percentage Length.", zh="创建百分比 Length。", api=["Length percent(float)"]),
    dict(id="wenyi::client::auto_length", cat="C++ Client · Helpers", display="auto_length()",
         en="Creates an auto Length.", zh="创建 auto Length。", api=["Length auto_length()"]),
    dict(id="wenyi::client::transparent", cat="C++ Client · Helpers", display="transparent()",
         en="Returns a fully transparent color.", zh="返回完全透明的颜色。",
         api=["constexpr Color transparent()"]),
    # C++ UI · App
    dict(id="wenyi::ui::ApplicationOptions", cat="C++ UI · App", display="ApplicationOptions",
         en="Application creation options: size, headless flag, renderer, driver, scale, FPS, platform/backend and font directory.",
         zh="应用创建选项：尺寸、无头标志、渲染器、驱动、缩放、帧率、平台/后端与字体目录。",
         api=["int width, height", "bool headless", "float content_scale", "wy_renderer renderer",
              "uint32_t max_fps", "std::string gpu_driver, platform_id, backend_id, font_dir"]),
    dict(id="wenyi::ui::WindowOptions", cat="C++ UI · App", display="WindowOptions",
         en="Composable window options: native window description plus show/focus flags.",
         zh="可组合窗口选项：原生窗口描述以及显示/聚焦标志。",
         api=["client::WindowOptions native", "bool show", "bool focus_root"]),
    dict(id="wenyi::ui::RunOptions", cat="C++ UI · App", display="RunOptions",
         en="Client loop options: frame/second limits, present toggle and frame/window callbacks.",
         zh="客户端循环选项：帧/秒限制、呈现开关以及帧/窗口回调。",
         api=["int max_frames", "double max_seconds", "bool present",
              "std::function<void(double)> on_frame",
              "std::function<void(const WindowEvent&)> on_window_event"]),
    dict(id="wenyi::ui::Application", cat="C++ UI · App", display="Application",
         en="Owns the runtime context and application runtime, and creates composable windows that share them.",
         zh="拥有运行时上下文与应用运行时，并创建共享它们的可组合窗口。",
         api=["static create(ApplicationOptions)", "context()", "runtime()", "headless()",
              "width()", "height()", "create_window(WindowOptions)"]),
    dict(id="wenyi::ui::Window", cat="C++ UI · App", display="Window",
         en="Composable UI window: root element, run loop, show/title/close and diagnostic capture/tree dump. Each Application::create_window call creates a separate native top-level window.",
         zh="可组合 UI 窗口：根元素、运行循环、显示/标题/关闭以及诊断截图/树转储。每次 Application::create_window 调用都会创建独立的原生顶层窗口。",
         api=["static create(Application&, WindowOptions)", "valid()", "headless()", "ui()",
              "native()", "context()", "root()", "show(bool)", "set_title(string_view)",
              "request_close()", "capture_bmp(path)", "dump_tree()", "commit(flags)",
              "present()", "request_frame()", "run(RunOptions)"], demo=True),
    dict(id="wenyi::ui::UiContext", cat="C++ UI · App", display="UiContext",
         en="Per-window UI context: root handle, shared application runtime access, root style/focus, key handlers and scroll-hook routing.",
         zh="每窗口 UI 上下文：根句柄、共享应用运行时访问、根样式/焦点、按键处理器与滚动钩子路由。",
         api=["context()", "runtime()", "root()", "set_root_style(Style)", "focus_root()", "request_frame()",
              "set_native_window(wy_window*)", "add_key_handler(handler)", "remove_key_handler(id)",
              "register_scroll(viewport, hook)", "unregister_scroll(viewport)", "ok()",
              "failure_status()", "failure_operation()", "failure_message()", "report(...)",
              "pump_posted()"]),
    dict(id="wenyi::ui::ScrollHook", cat="C++ UI · App", display="ScrollHook",
         en="Interface used by UiContext to route wheel and pointer-drag input to a client scroll viewport.",
         zh="UiContext 用来把滚轮和指针拖动输入路由到客户端滚动视口的接口。",
         api=["wheel(delta_y)", "pointer_down(event)", "pointer_move(event)", "pointer_up(event)",
              "pointer_cancel()"]),
    # C++ UI · Layout
    dict(id="wenyi::ui::Element", cat="C++ UI · Layout", display="Element",
         en="Base non-owning view over a public component. Every UI widget derives from it; it exposes layout, visibility, focus, a11y and events.",
         zh="公共组件之上的非拥有基类视图。所有 UI 控件都继承它；提供布局、可见性、焦点、无障碍与事件。",
         api=["Element(parent, Style)", "valid()", "ui(), context(), component(), handle(), type_id()",
              "style(), text_style()", "background(), border(), border_width(), border_color(), radius()",
              "padding(), margin(), gap()", "width(), height(), width_percent(), height_percent()",
              "min_width(), min_height(), max_width(), max_height()", "flex_grow(), flex_shrink(), flex(), flex_basis()",
              "align_items(), align_self(), justify_content(), display()", "overflow(), opacity(), z_index()",
              "absolute(), relative(), left(), top(), right(), bottom(), cursor()", "visible(), enabled(), focus(), blur()",
              "is_enabled(), is_visible(), is_focused()", "debug_name(), tooltip(), a11y()", "add(child)",
              "layout(), slots()", "compose(body)", "destroy()"]),
    dict(id="wenyi::ui::Component", cat="C++ UI · Layout", display="Component",
         en="Explicit generic component host (native type 1) for client-owned composition.",
         zh="用于客户端自有组合的显式通用组件宿主（原生类型 1）。",
         api=["Component(parent, Style)"], demo=True),
    dict(id="wenyi::ui::Container", cat="C++ UI · Layout", display="Container",
         en="Native container layout box for grouping and nesting child elements.",
         zh="原生容器布局盒，用于分组和嵌套子元素。",
         api=["Container(parent, Style)", "Container(other Container&, Style)", "Container(UiContext&, Style)"], demo=True),
    dict(id="wenyi::ui::Row", cat="C++ UI · Layout", display="Row",
         en="Horizontal flex row with configurable gap, alignment and justification.",
         zh="可配置间距、对齐与分布的水平弹性行。",
         api=["Row(parent, Style)"], demo=True),
    dict(id="wenyi::ui::Column", cat="C++ UI · Layout", display="Column",
         en="Vertical flex column with configurable gap, alignment and justification.",
         zh="可配置间距、对齐与分布的垂直弹性列。",
         api=["Column(parent, Style)"], demo=True),
    dict(id="wenyi::ui::Slot", cat="C++ UI · Layout", display="Slot",
         en="Named Container used as a stable insertion point in a composition.",
         zh="作为组合中稳定插入点的具名 Container。",
         api=["Slot(parent, name, Style)", "name()"], demo=True),
    dict(id="wenyi::ui::Divider", cat="C++ UI · Layout", display="Divider",
         en="Native horizontal or vertical separator line.",
         zh="原生水平或垂直分隔线。",
         api=["Divider(parent, vertical, thickness, color)", "vertical()", "thickness()", "color()"], demo=True),
    dict(id="wenyi::ui::Spacer", cat="C++ UI · Layout", display="Spacer",
         en="Fixed-size empty layout spacer in a row or column.",
         zh="行或列中的固定尺寸空白布局间隔。",
         api=["Spacer(parent, size, vertical)", "size()", "vertical()"], demo=True),
    dict(id="wenyi::ui::FocusScope", cat="C++ UI · Layout", display="FocusScope",
         en="Focus group with explicit focusable registration, next/previous traversal, focus trapping and composite roving-focus/selection configuration, actions, queries and events.",
         zh="焦点组，支持显式焦点元素注册、前后遍历、焦点捕获，以及组合控件的漫游焦点/选择配置、动作、查询与事件。",
         api=["FocusScope(parent, Style)", "focus_first()", "focus_last()", "focus_next()", "focus_prev()",
              "clear_focusables()", "add_focusable(Element&)", "remove_focusable(Element&)",
              "activate(), deactivate()", "trap_focus(), active()", "return_focus(Element&)",
              "focus_scope(Element&)", "focusable_count(), focus_index()",
              "composite_orientation(value)", "composite_loop(bool)", "composite_selection_mode(value)",
              "composite_follow_focus(bool)", "composite_follow_selection(bool)", "composite_rtl(bool)",
              "composite_typeahead(bool / text)", "composite_page_stride(value)",
              "composite_active_index(index)", "composite_set_active(index, focus)",
              "composite_home(), composite_end()", "composite_page_up(), composite_page_down()",
              "composite_select(index, mode), composite_select_all(), composite_clear_selection()",
              "composite_state(), composite_item(index)"], demo=True),
    dict(id="wenyi::ui::Overlay", cat="C++ UI · Layout", display="Overlay",
         en="Absolutely positioned Container composition helper for client-owned overlays.",
         zh="用于客户端自有浮层的绝对定位 Container 组合辅助。",
         api=["Overlay(parent, Style, z_index)"], demo=True),
    dict(id="wenyi::ui::Fragment", cat="C++ UI · Layout", display="Fragment",
         en="Base composition fragment that builds itself into a parent element.",
         zh="将自身构建到父元素中的组合片段基类。",
         api=["build(Element&)", "mount(Element&)"]),
    dict(id="wenyi::ui::FunctionFragment", cat="C++ UI · Layout", display="FunctionFragment",
         en="Fragment backed by a callable body.", zh="由可调用体支撑的片段。",
         api=["FunctionFragment(std::function<void(Element&)>)", "build(Element&)"]),
    # C++ UI · Controls
    dict(id="wenyi::ui::Text", cat="C++ UI · Controls", display="Text",
         en="Read-only UTF-8 text with TextRole-based defaults. Use for labels, headings and prose.",
         zh="带 TextRole 默认值的只读 UTF-8 文本。用于标签、标题与说明文字。",
         api=["Text(parent, text, TextRole)", "text()", "color()", "size()", "align()", "wrap()",
              "selectable(), copy()", "selection_start(), selection_end()"], demo=True),
    dict(id="wenyi::ui::Button", cat="C++ UI · Controls", display="Button",
         en="Native push button with variant, size, disabled state and activation callback.",
         zh="原生按钮，支持变体、尺寸、禁用状态与激活回调。",
         api=["Button(parent, label, variant, size)", "label()", "variant()", "size()", "disabled()",
              "on_activate(callback)", "activate()"], demo=True),
    dict(id="wenyi::ui::IconButton", cat="C++ UI · Controls", display="IconButton",
         en="Fixed-size icon button. The client wrapper supplies a text glyph child and uses native activation.",
         zh="固定尺寸图标按钮。客户端封装提供文字字形子节点并使用原生激活。",
         api=["IconButton(parent, glyph, size)", "glyph()", "icon(texture_handle)", "size()", "variant()",
              "disabled()", "on_activate(callback)", "activate()"], demo=True),
    dict(id="wenyi::ui::Input", cat="C++ UI · Controls", display="Input",
         en="Single-line text input with placeholder, size, read-only/secure/max-length, editing actions, text and IME events.",
         zh="单行文本输入，支持占位符、尺寸、只读/密码/最大长度、编辑动作、文本与 IME 事件。",
         api=["Input(parent, placeholder, size)", "placeholder()", "value()", "size()", "disabled()",
              "read_only(), secure(), max_length()", "undo(), redo(), copy(), cut(), paste(), clear()",
              "caret(), selection_start(), selection_end()", "on_text_input(callback)", "on_ime(callback)"], demo=True),
    dict(id="wenyi::ui::TextArea", cat="C++ UI · Controls", display="TextArea",
         en="Multi-line text editor with wrapping, editing actions and text input events.",
         zh="多行文本编辑器，支持换行、编辑动作与文本输入事件。",
         api=["TextArea(parent, placeholder, size)", "placeholder()", "value()", "read_only(), secure(), max_length()",
              "size(), disabled()", "undo(), redo(), copy(), cut(), paste(), clear()", "caret(), selection_*()",
              "on_text_input(callback)"], demo=True),
    dict(id="wenyi::ui::Term", cat="C++ UI · Controls", display="Term",
         en="Native terminal component (type 27) with libvterm parsing, scrollback, selection, search, mouse/IME input and explicit palette properties.",
         zh="原生终端组件（类型 27），支持 libvterm 解析、回滚、选择、搜索、鼠标/IME 输入与显式调色板属性。",
         api=["Term(parent, Style)", "write(bytes)", "send_text(text)", "paste(text)", "resize(cols, rows)",
              "cell_size(width, height)", "scroll_to(offset)", "scroll_lines(delta)",
              "set_selection(start_row, start_col, end_row, end_col)", "clear_selection()", "clear_scrollback()",
              "reset()", "set_palette_color(index, color)", "search(query, flags, out_count)",
              "title()", "selected_text()", "row_text(row)", "columns()", "rows()", "cursor_row()",
              "cursor_column()", "scroll_offset()", "scrollback_rows()", "alternate_screen()"], demo=True),
    # C++ UI · Form
    dict(id="wenyi::ui::MediaView", cat="C++ UI · Display", display="MediaView",
         en="Native unified audio/video view (type 29) over the optional dynamically loaded external media core, with transport controls and explicit local properties.",
         zh="原生统一音视频视图（类型 29），通过可选动态加载的外部媒体核心工作，提供传输控件与显式本地属性。",
         api=["MediaView(parent, Style)", "source(value)", "play()", "pause()", "stop()", "toggle()",
              "reload()", "seek(position_ms)", "seek_relative(delta_ms)", "volume(value)", "mute(value)",
              "toggle_mute()", "loop(value)", "autoplay(value)", "playback_rate(value)",
              "controls_visible(value)", "audio_only(value)", "state()", "position()", "duration()",
              "title()", "backend_available()"]),
    dict(id="wenyi::ui::Checkbox", cat="C++ UI · Form", display="Checkbox",
         en="Checkbox with label, checked/indeterminate state, size, disabled state and change event.",
         zh="复选框，支持标签、选中/不确定状态、尺寸、禁用状态与变更事件。",
         api=["Checkbox(parent, label, checked, size)", "label(), checked(), indeterminate()", "size(), disabled()",
              "toggle()", "on_change(callback)"], demo=True),
    dict(id="wenyi::ui::Radio", cat="C++ UI · Form", display="Radio",
         en="Radio button in a numeric group; selecting one updates the group.",
         zh="数值分组中的单选框；选中一个会更新该组。",
         api=["Radio(parent, label, selected, group, size)", "label(), group(), size(), disabled()",
              "selected(), select()", "on_select(callback)"], demo=True),
    dict(id="wenyi::ui::Toggle", cat="C++ UI · Form", display="Toggle",
         en="On/off switch with label, size, disabled state and change event.",
         zh="带标签、尺寸、禁用状态与变更事件的开关。",
         api=["Toggle(parent, label, enabled, size)", "label(), checked(), size(), disabled()", "toggle()",
              "on_change(callback)"], demo=True),
    dict(id="wenyi::ui::Range", cat="C++ UI · Form", display="Range",
         en="Numeric slider with min/max/step, value text and change event.",
         zh="带最小值/最大值/步长、数值文本与变更事件的数值滑块。",
         api=["Range(parent, value, min, max, step, size)", "value(), minimum(), maximum(), step()", "size(), disabled()",
              "increment(), decrement()", "on_change(callback)"], demo=True),
    # C++ UI · Display
    dict(id="wenyi::ui::Badge", cat="C++ UI · Display", display="Badge",
         en="Small count or short-text badge with max-count formatting.",
         zh="带最大计数格式的小型计数或短文本徽标。",
         api=["Badge(parent, text)", "text()", "count(), max_count()", "clear()"], demo=True),
    dict(id="wenyi::ui::ProgressBar", cat="C++ UI · Display", display="ProgressBar",
         en="Native progress bar with progress, vertical layout, deterministic indeterminate segment and host tick.",
         zh="原生进度条，支持进度、垂直布局、确定性不确定进度段与宿主 tick 驱动。",
         api=["ProgressBar(parent, progress)", "progress()", "vertical()", "indeterminate()", "tick()"], demo=True),
    dict(id="wenyi::ui::Spinner", cat="C++ UI · Display", display="Spinner",
         en="Indeterminate spinner; the host advances it with tick(seconds).",
         zh="不确定进度加载指示器；宿主通过 tick(seconds) 推进。",
         api=["Spinner(parent, size)", "size()", "tick(seconds)"], demo=True),
    # C++ UI · Data & Scroll
    dict(id="wenyi::ui::ListItem", cat="C++ UI · Data & Scroll", display="ListItem",
         en="Text/height/accessibility record produced by a ListModel.",
         zh="由 ListModel 产生的文本/高度/无障碍记录。",
         api=["std::string text, a11y_name", "float height", "A11yRole role"]),
    dict(id="wenyi::ui::ListModel", cat="C++ UI · Data & Scroll", display="ListModel",
         en="Data-provider interface for the native virtualized List. The model must outlive its binding.",
         zh="原生虚拟化 List 的数据提供接口。模型必须比绑定存活更久。",
         api=["count()", "item(index)", "text(index)"]),
    dict(id="wenyi::ui::List", cat="C++ UI · Data & Scroll", display="List",
         en="Native virtualized list with item selection, scrolling, data-source binding and queries.",
         zh="原生虚拟化列表，支持条目选择、滚动、数据源绑定与查询。",
         api=["List(parent, height, item_height)", "item_height(), append_item(), clear_items()", "set_item_count(), set_item_text(), remove_item()",
              "select(), selected_index(), item_count()", "offset(), max_offset(), scroll_to(), scroll_by()", "refresh()",
              "on_selection_changed(), on_scrolled(), on_item_activated()", "data_source(model), clear_data_source(), notify_data()",
              "item_text(), visible_range(), scroll_metrics()", "materialized_count(), first_materialized(), last_materialized()"], demo=True),
    dict(id="wenyi::ui::ScrollView", cat="C++ UI · Data & Scroll", display="ScrollView",
         en="Client-owned vertical or horizontal scroll viewport: clip layer, translated content, wheel handling and Chrome-like scrollbar thumb.",
         zh="客户端自有的垂直或水平滚动视口：裁剪层、平移内容、滚轮处理与 Chrome 风格滚动条拇指。",
         api=["ScrollView(parent, height, viewport_style, horizontal)", "viewport(), content(), thumb(), track()", "sync()",
              "scroll_to(offset)", "offset(), maximum()"], demo=True),
    dict(id="wenyi::ui::ScrollState", cat="C++ UI · Data & Scroll", display="ScrollState",
         en="ScrollHook implementation that owns the active-axis viewport offset, thumb geometry and pointer drag.",
         zh="拥有活动轴视口偏移、拇指几何与指针拖动的 ScrollHook 实现。",
         api=["wheel(delta_y)", "pointer_down/move/up/cancel()", "set_offset(value)", "apply()",
              "sync_layout(viewport_h, content_h)"]),
    dict(id="wenyi::ui::ScrollArea", cat="C++ UI · Data & Scroll", display="ScrollArea",
         en="Native vertical or horizontal scroll area with offset/extent properties, orientation and scroll actions; content is clipped by core.",
         zh="原生垂直或水平滚动区域，提供偏移/范围属性、方向与滚动动作；内容由核心裁剪。",
         api=["ScrollArea(parent, height)", "offset()", "viewport_extent(), content_extent()", "max_offset()",
              "vertical()", "scroll_to(), scroll_by()", "ensure_visible(Element&)", "on_scroll(callback)"], demo=True),
    dict(id="wenyi::ui::ScrollBar", cat="C++ UI · Data & Scroll", display="ScrollBar",
         en="Native scrollbar with Chrome-like defaults, value/min/max, thickness, orientation and drag state.",
         zh="采用 Chrome 风格默认外观的原生滚动条，支持值/最小/最大、厚度、方向与拖动状态。",
         api=["ScrollBar(parent, vertical, value, min, max, thickness)", "value(), minimum(), maximum()",
              "thickness(), vertical()", "dragging()", "increment(), decrement()", "on_change(callback)"], demo=True),
    # C++ UI · Overlays
    dict(id="wenyi::ui::Popup", cat="C++ UI · Overlays", display="Popup",
         en="Generic native popup (type 30) with anchor/trigger placement, collision and arrow options, layer/modal/focus/dismiss policy, focus restoration, placement/layer queries and lifecycle events.",
         zh="基于原生 30 型组件的通用弹出层，支持锚点/触发器定位、碰撞与箭头选项、层级/模态/焦点/关闭策略、焦点恢复、位置与层级查询以及生命周期事件。",
         api=["Popup(parent)", "anchor(Element&)", "trigger(Element&)", "detach_trigger()",
              "placement(value)", "offset(x, y)", "collision_padding(value)", "arrow_size(value)",
              "match_anchor_width(bool)", "rtl(bool)", "layer_z(z)", "modal(bool)",
              "focus_trap(bool)", "close_on_escape(bool)", "close_on_backdrop(bool)",
              "close_on_focus_loss(bool)", "scroll_lock(bool)", "return_focus(Element&)",
              "return_focus_fallback(Element&)", "open(bool), open()", "show(), hide()",
              "dismiss(), dismiss(reason)", "open_at(x, y)", "placement_info(), layer_info()",
              "on_dismiss_requested(callback)", "on_dismissed(callback)", "on_opened(callback)",
              "on_trigger_changed(callback)", "on_closed(callback)"], demo=False),
    dict(id="wenyi::ui::Tooltip", cat="C++ UI · Overlays", display="Tooltip",
         en="Native tooltip anchored to an element, with delay, show/hide/dismiss and host tick.",
         zh="锚定到元素的原生工具提示，支持延迟、显示/隐藏/关闭与宿主 tick。",
         api=["Tooltip(parent, text)", "text()", "anchor(Element&)", "delay_ms()", "open()", "show(), hide(), dismiss()",
              "tick(seconds)", "on_shown(), on_hidden()"], demo=True),
    dict(id="wenyi::ui::Modal", cat="C++ UI · Overlays", display="Modal",
         en="Native modal dialog with title/message, open state, escape/backdrop dismissal, focus trap, built-in close and footer Confirm/Cancel buttons, and lifecycle events.",
         zh="原生模态对话框，支持标题/消息、打开状态、Esc/背景关闭、焦点捕获、内置关闭按钮与底部确认/取消按钮，以及生命周期事件。",
         api=["Modal(parent, title, message)", "title(), message()", "open()", "modal(), close_on_escape()",
              "close_on_backdrop(), focus_trap()", "return_focus(Element&)", "trigger(Element&), detach_trigger()",
              "close_label(), confirm_label(), cancel_label()", "confirm(), cancel(), dismiss()",
              "on_confirmed(), on_canceled(), on_dismissed()", "on_opened(), on_closed(), on_shown(), on_hidden()",
              "on_trigger_changed(callback)"], demo=True),
    dict(id="wenyi::ui::Notification", cat="C++ UI · Overlays", display="Notification",
         en="Native transient notification with message, duration/delay, queue limits, show/hide/dismiss, built-in dismiss button and lifecycle events.",
         zh="原生瞬时通知，支持消息、持续时间/延迟、队列限制、显示/隐藏/关闭、内置关闭按钮与生命周期事件。",
         api=["Notification(parent, message)", "message()", "duration_ms(), delay_ms(), queue_max()",
              "trigger(Element&), detach_trigger()", "dismiss_label()", "open()", "show(), hide(), dismiss()",
              "remaining_ms(), queue_count()", "tick(seconds)", "on_shown(), on_hidden(), on_dismissed()",
              "on_trigger_changed(callback)"], demo=True),
    dict(id="wenyi::ui::ContextMenu", cat="C++ UI · Overlays", display="ContextMenu",
         en="Plain ContextMenu popup over native type 28 with business menu items, open_at/attach_to dispatch and framework-owned pointer/keyboard/a11y behavior.",
         zh="基于原生 28 型组件的 ContextMenu 弹出菜单，支持业务菜单项、open_at/attach_to 分发以及框架自有的指针、键盘与无障碍行为。",
         api=["ContextMenu(parent)", "item(label)", "clear_items(), item_height()",
              "open_at(x, y)", "close(), dismiss()", "attach_to(Element&)",
              "open(), item_count()", "on_item_activated(callback), on_dismissed(callback)"]),
    # C++ UI · Reactive
    dict(id="wenyi::ui::State", cat="C++ UI · Reactive", display="State<T>",
         en="Typed observable wrapper over the core AppStore for scalar and string values, plus opaque codec-backed custom types via StateCodec<T>, with app/page/window scoped factories; unspecialized types use a documented observer compatibility bridge.",
         zh="面向标量与字符串值以及通过 StateCodec<T> 编码的自定义 opaque 类型的核心 AppStore 可观察封装，支持应用/页面/窗口作用域工厂；未特化类型使用已文档化的观察者兼容桥。",
         api=["State()", "State(T)", "static create(app, ...)", "static create(ui, ...)",
              "static attach(app, slice, key, fallback)", "get()", "set(value)",
              "try_set(value)", "read()", "update(fn)", "subscribe(listener)",
              "runtime_backed()", "native_store()", "store_slice()", "store_key()",
              "runtime_app()"], demo=True),
    dict(id="wenyi::ui::Subscription", cat="C++ UI · Reactive", display="Subscription",
         en="Move-only cancellation token returned by State::subscribe and bind helpers.",
         zh="State::subscribe 与绑定辅助函数返回的只移取消令牌。",
         api=["Subscription()", "reset()", "active()"]),
    dict(id="wenyi::ui::bind", cat="C++ UI · Reactive", display="bind()",
         en="Subscribes a setter to a state and invokes it immediately with the current value.",
         zh="把 setter 订阅到状态，并立即用当前值调用一次。",
         api=["Subscription bind(const State<T>&, Setter)"], demo=True),
    dict(id="wenyi::ui::bind_text", cat="C++ UI · Reactive", display="bind_text()",
         en="One-way binding from State<string> to a Text element.",
         zh="从 State<string> 到 Text 元素的单向绑定。",
         api=["Subscription bind_text(Text&, const State<std::string>&)"], demo=True),
    dict(id="wenyi::ui::bind_value", cat="C++ UI · Reactive", display="bind_value()",
         en="One-way binding from a state to Input, TextArea or Range values.",
         zh="从状态到 Input、TextArea 或 Range 值的单向绑定。",
         api=["bind_value(Input&, State<string>)", "bind_value(TextArea&, State<string>)",
              "bind_value(Range&, State<double>)"], demo=True),
    dict(id="wenyi::ui::bind_checked", cat="C++ UI · Reactive", display="bind_checked()",
         en="One-way binding from State<bool> to Checkbox or Toggle checked state.",
         zh="从 State<bool> 到 Checkbox 或 Toggle 选中状态的单向绑定。",
         api=["bind_checked(Checkbox&, State<bool>)", "bind_checked(Toggle&, State<bool>)"], demo=True),
    dict(id="wenyi::ui::bind_selected", cat="C++ UI · Reactive", display="bind_selected()",
         en="One-way binding from State<bool> to a Radio selected state.",
         zh="从 State<bool> 到 Radio 选中状态的单向绑定。",
         api=["bind_selected(Radio&, State<bool>)"], demo=True),
    dict(id="wenyi::ui::bind_progress", cat="C++ UI · Reactive", display="bind_progress()",
         en="One-way binding from State<double> to a ProgressBar.",
         zh="从 State<double> 到 ProgressBar 的单向绑定。",
         api=["bind_progress(ProgressBar&, State<double>)"], demo=True),
    dict(id="wenyi::ui::bind_count", cat="C++ UI · Reactive", display="bind_count()",
         en="One-way binding from State<int64_t> to a Badge count.",
         zh="从 State<int64_t> 到 Badge 计数的单向绑定。",
         api=["bind_count(Badge&, State<int64_t>)"], demo=True),
    dict(id="wenyi::ui::bind_enabled", cat="C++ UI · Reactive", display="bind_enabled()",
         en="One-way binding from State<bool> to an element's enabled state.",
         zh="从 State<bool> 到元素启用状态的单向绑定。",
         api=["bind_enabled(Element&, State<bool>)"], demo=True),
    dict(id="wenyi::ui::bind_visible", cat="C++ UI · Reactive", display="bind_visible()",
         en="One-way binding from State<bool> to an element's visible state.",
         zh="从 State<bool> 到元素可见状态的单向绑定。",
         api=["bind_visible(Element&, State<bool>)"], demo=True),
    # C++ Client · App Runtime
    dict(id="wenyi::client::AppFeature", cat="C++ Client · App Runtime", display="AppFeature",
         en="Feature bit identifiers for the application runtime ABI.",
         zh="应用运行时 ABI 的特性位标识。",
         api=["kStore", "kTransactions", "kSelectors", "kBindings", "kSubscriptions",
              "kTasks", "kComponents", "kPages", "kRouter", "kWindows", "kMessages",
              "kWindowRouter", "kContext", "kKeyedChildren", "kRouterRestore",
              "kMessageRequests", "kWindowTasks", "kPageLoaders", "kTimers",
              "kPageScopes", "kPageViewState", "kErrorBoundaries",
              "kSceneContextBuilders", "kNativeForwarding", "kRuntimeHistory"]),
    dict(id="wenyi::client::AppInfo", cat="C++ Client · App Runtime", display="AppInfo",
         en="Decoded application runtime identity, feature bits and live object counters.",
         zh="解码后的应用运行时标识、特性位与活动对象计数。",
         api=["uint32_t abi_major, abi_minor, abi_revision, feature_level",
              "uint64_t feature_bits", "object counters", "supports(feature)"]),
    dict(id="wenyi::client::App", cat="C++ Client · App Runtime", display="App",
         en="RAII owner of wy_app over the additive application runtime C ABI.",
         zh="基于附加应用运行时 C ABI 的 wy_app RAII 所有者。",
         api=["static supports(feature)", "static create()",
              "static create(context)", "native_handle()", "context_handle()", "info()",
              "error()", "clear_error()", "request_frame()", "store()", "tasks()",
              "windows()", "messages()", "components()", "router()"]),
    dict(id="wenyi::client::Value", cat="C++ Client · App Runtime", display="Value",
         en="Move/copy-safe RAII wrapper for wy_value scalar, string and opaque payloads.",
         zh="wy_value 标量、字符串与 opaque 载荷的移动/复制安全 RAII 封装。",
         api=["static adopt(raw)", "static borrowed(raw)", "static none()", "static from_i64()",
              "static from_u64()", "static from_f64()", "static from_bool()",
              "static from_handle()", "static from_color()", "static from_rect()",
              "static from_string()", "static from_opaque()", "kind()", "is_kind()", "is_none()",
              "raw()", "as_i64()", "as_f64()", "as_bool()", "as_string()", "as_handle()",
              "Value()", "operator=", "~Value()"]),
    dict(id="wenyi::client::StoreScope", cat="C++ Client · App Runtime", display="StoreScope",
         en="AppStore slice scope: app, window, page or component.",
         zh="AppStore 分片作用域：应用、窗口、页面或组件。",
         api=["kApp", "kWindow", "kPage", "kComponent"]),
    dict(id="wenyi::client::FieldDesc", cat="C++ Client · App Runtime", display="FieldDesc",
         en="Schema field descriptor: key, value kind, flags and diagnostic name.",
         zh="模式字段描述：键、值类型、标志与诊断名称。",
         api=["uint64_t key", "uint32_t value_kind, flags", "std::string name"]),
    dict(id="wenyi::client::SliceDesc", cat="C++ Client · App Runtime", display="SliceDesc",
         en="Slice creation descriptor: stable id, scope, owner, name and field schema.",
         zh="分片创建描述：稳定 ID、作用域、所有者、名称与字段模式。",
         api=["uint64_t id, owner", "StoreScope scope", "uint32_t flags",
              "std::string name", "std::vector<FieldDesc> fields"]),
    dict(id="wenyi::client::SelectorDep", cat="C++ Client · App Runtime", display="SelectorDep",
         en="Selector dependency pair of store slice and field key.",
         zh="选择器依赖项：存储分片与字段键。" ,
         api=["StoreSlice slice", "uint64_t key"]),
    dict(id="wenyi::client::Slice", cat="C++ Client · App Runtime", display="Slice",
         en="RAII owner of an AppStore slice created through Store::create_slice.",
         zh="通过 Store::create_slice 创建的 AppStore 分片的 RAII 所有者。",
         api=["id()", "valid()", "destroy()", "release()"]),
    dict(id="wenyi::client::Transaction", cat="C++ Client · App Runtime", display="Transaction",
         en="RAII AppStore transaction with explicit commit or rollback and automatic rollback.",
         zh="显式提交或回滚并在析构时自动回滚的 AppStore 事务 RAII 封装。",
         api=["id()", "active()", "commit()", "rollback()"]),
    dict(id="wenyi::client::StoreSubscription", cat="C++ Client · App Runtime",
         display="StoreSubscription",
         en="RAII store field subscription; reset unsubscribes and is callback-safe.",
         zh="存储字段订阅 RAII 封装；reset 取消订阅且对回调安全。",
         api=["id()", "active()", "reset()"]),
    dict(id="wenyi::client::SelectorSubscription", cat="C++ Client · App Runtime",
         display="SelectorSubscription",
         en="RAII selector change subscription.",
         zh="选择器变更订阅的 RAII 封装。",
         api=["id()", "active()", "reset()"]),
    dict(id="wenyi::client::Binding", cat="C++ Client · App Runtime", display="Binding",
         en="RAII slice/selector to component property binding.",
         zh="分片/选择器到组件属性的绑定 RAII 封装。",
         api=["id()", "active()", "reset()"]),
    dict(id="wenyi::client::Store", cat="C++ Client · App Runtime", display="Store",
         en="Borrowed AppStore view: slices, transactions, selectors, subscriptions and bindings.",
         zh="借用的 AppStore 视图：分片、事务、选择器、订阅与绑定。",
         api=["native_handle()", "create_slice()", "destroy_slice()", "set()", "remove()",
              "get()", "contains()", "begin_transaction()", "create_selector()",
              "destroy_selector()", "selector_get()", "subscribe()", "subscribe_selector()",
              "bind_slice()", "bind_selector()", "unbind()"]),
    dict(id="wenyi::client::Selector", cat="C++ Client · App Runtime", display="Selector",
         en="RAII owner of a lazy AppStore selector with compute callback and dependencies.",
         zh="带计算回调与依赖项的惰性 AppStore 选择器 RAII 所有者。",
         api=["id()", "valid()", "get()", "subscribe()", "destroy()"]),
    # C++ Client · App Components
    dict(id="wenyi::client::ComponentUpdatePolicy", cat="C++ Client · App Components",
         display="ComponentUpdatePolicy",
         en="Component prop update policy: bind only, structural rebuild or manual rebuild.",
         zh="组件属性更新策略：仅绑定、结构重建或手动重建。",
         api=["kBindOnly", "kRebuild", "kManual"]),
    dict(id="wenyi::client::EffectPhase", cat="C++ Client · App Components", display="EffectPhase",
         en="Effect callback phase: run or cleanup.",
         zh="副作用回调阶段：运行或清理。",
         api=["kRun", "kCleanup"]),
    dict(id="wenyi::client::SlotDef", cat="C++ Client · App Components", display="SlotDef",
         en="Named application component slot definition.",
         zh="命名的应用组件插槽定义。",
         api=["uint64_t key", "std::string name", "bool required"]),
    dict(id="wenyi::client::ComponentBuildContext", cat="C++ Client · App Components",
         display="ComponentBuildContext",
         en="Borrowed build context for a component builder callback.",
         zh="组件构建回调接收的借用构建上下文。",
         api=["wy_app* app", "ComponentInstanceId instance", "wy_component parent",
              "wy_context* scene_context"]),
    dict(id="wenyi::client::AppValue", cat="C++ Client · App Components", display="AppValue",
         en="Keyed runtime component prop or local-state value.",
         zh="带键的运行时组件属性或本地状态值。",
         api=["uint64_t key", "Value value"]),
    dict(id="wenyi::client::ComponentDefDesc", cat="C++ Client · App Components",
         display="ComponentDefDesc",
         en="Definition descriptor: id, props/state/slots schema, build callback and update policy.",
         zh="定义描述：ID、props/state/slots 模式、构建回调与更新策略。",
         api=["ComponentDefId id", "std::string name", "props/state/slots vectors",
              "ComponentUpdatePolicy update_policy", "build callback"]),
    dict(id="wenyi::client::ComponentInstanceDesc", cat="C++ Client · App Components",
         display="ComponentInstanceDesc",
         en="Instance descriptor: definition, parent, key, owner, props and scene-context override.",
         zh="实例描述：定义、父级、键、所有者、属性与场景上下文覆盖。",
         api=["ComponentDefId definition", "wy_component parent", "uint64_t key, owner",
              "std::vector<AppValue> props", "ComponentInstanceId parent_instance",
              "wy_context* scene_context"]),
    dict(id="wenyi::client::KeyedChildDesc", cat="C++ Client · App Components",
         display="KeyedChildDesc",
         en="Desired keyed child for keyed reconciliation.",
         zh="键控协调所需的键控子实例描述。",
         api=["ComponentDefId definition", "uint64_t key", "std::vector<AppValue> props"]),
    dict(id="wenyi::client::ComponentErrorBoundaryDesc", cat="C++ Client · App Components",
         display="ComponentErrorBoundaryDesc",
         en="Component error boundary fallback callback and retry cap.",
         zh="组件错误边界回退回调与重试上限。",
         api=["fallback callback", "uint32_t max_retries"]),
    dict(id="wenyi::client::BoundaryInfo", cat="C++ Client · App Components",
         display="BoundaryInfo",
         en="Boundary state snapshot: configured, fallback active, retry count and error status.",
         zh="边界状态快照：已配置、回退激活、重试次数与错误状态。",
         api=["bool configured, fallback_active", "uint32_t retry_count",
              "Status error_status", "uint64_t error_origin, fallback_builds"]),
    dict(id="wenyi::client::ComponentDefinition", cat="C++ Client · App Components",
         display="ComponentDefinition",
         en="Borrowed handle to a registered application component definition.",
         zh="已注册应用组件定义的借用句柄。",
         api=["id()", "valid()", "unregister()", "require_context()"]),
    dict(id="wenyi::client::ComponentInstance", cat="C++ Client · App Components",
         display="ComponentInstance",
         en="Borrowed handle to an application component instance with props, state, slots, effects and boundaries.",
         zh="应用组件实例的借用句柄，提供属性、状态、插槽、副作用与边界操作。",
         api=["id()", "valid()", "destroy()", "set_props()", "get_prop()", "get_props()",
              "set_key()", "find_child()", "get_state()", "set_state()",
              "request_rebuild()", "root()", "slot_attach()", "slot_get()",
              "slot_detach()", "add_effect()", "remove_effect()", "run_effects()",
              "set_error_handler()", "error()", "set_error_boundary()", "retry()",
              "boundary_info()", "set_context()", "get_context()", "reconcile_children()"]),
    dict(id="wenyi::client::ComponentModel", cat="C++ Client · App Components",
         display="ComponentModel",
         en="Runtime component view: register definitions and create, find or destroy instances.",
         zh="运行时组件视图：注册定义以及创建、查找或销毁实例。",
         api=["register_definition()", "unregister_definition()", "create_instance()",
              "destroy_instance()", "find_instance()"]),
    # C++ Client · App Pages
    dict(id="wenyi::client::RouteCachePolicy", cat="C++ Client · App Pages",
         display="RouteCachePolicy",
         en="Page cache policy: recreate on activation or retain the native root.",
         zh="页面缓存策略：激活时重建或保留原生根节点。",
         api=["kNone", "kRetain"]),
    dict(id="wenyi::client::RoutePresentation", cat="C++ Client · App Pages",
         display="RoutePresentation",
         en="Route presentation mode: page or modal.",
         zh="路由呈现模式：页面或模态。",
         api=["kPage", "kModal"]),
    dict(id="wenyi::client::PageLoadState", cat="C++ Client · App Pages", display="PageLoadState",
         en="Async page loader state: idle, loading, ready, error or canceled.",
         zh="异步页面加载器状态：空闲、加载中、完成、错误或已取消。",
         api=["kIdle", "kLoading", "kReady", "kError", "kCanceled"]),
    dict(id="wenyi::client::PageContext", cat="C++ Client · App Pages", display="PageContext",
         en="Borrowed page callback context: app, page, route, parent, params, window and scene context.",
         zh="页面回调借用上下文：应用、页面、路由、父级、参数、窗口与场景上下文。",
         api=["wy_app* app", "PageId page", "RouteId route", "wy_component parent",
              "params pointer/count", "AppWindowId window", "wy_context* scene_context",
              "param(key)"]),
    dict(id="wenyi::client::RouteDesc", cat="C++ Client · App Pages", display="RouteDesc",
         en="Route registration descriptor with path, param schema, page ops and cache/presentation policy.",
         zh="路由注册描述，包含路径、参数模式、页面操作与缓存/呈现策略。",
         api=["RouteId id", "std::string path, name", "std::vector<FieldDesc> params",
              "RouteCachePolicy cache_policy", "RoutePresentation presentation",
              "build/enter/leave/can_leave/dispose callbacks"]),
    dict(id="wenyi::client::RouteEntry", cat="C++ Client · App Pages", display="RouteEntry",
         en="Navigation stack restore entry: route id and typed params.",
         zh="导航栈恢复条目：路由 ID 与类型化参数。",
         api=["RouteId route", "std::vector<AppValue> params"]),
    dict(id="wenyi::client::PageLoaderDesc", cat="C++ Client · App Pages", display="PageLoaderDesc",
         en="Async page loader start/cancel/complete callbacks.",
         zh="异步页面加载器启动/取消/完成回调。",
         api=["start callback", "cancel callback", "complete callback"]),
    dict(id="wenyi::client::PageErrorBoundaryDesc", cat="C++ Client · App Pages",
         display="PageErrorBoundaryDesc",
         en="Page/route error boundary fallback callback and retry cap.",
         zh="页面/路由错误边界回退回调与重试上限。",
         api=["fallback callback", "uint32_t max_retries"]),
    dict(id="wenyi::client::PageLoadInfo", cat="C++ Client · App Pages", display="PageLoadInfo",
         en="Async loader snapshot: state, active load handle, attempts, status and optional value.",
         zh="异步加载器快照：状态、活动加载句柄、尝试次数、状态与可选值。",
         api=["PageLoadState state", "PageLoadId load", "uint32_t attempts", "Status status",
              "bool has_value", "Value value"]),
    dict(id="wenyi::client::PageViewState", cat="C++ Client · App Pages", display="PageViewState",
         en="Captured page view state: focus target and scrollable count.",
         zh="已捕获的页面视图状态：焦点目标与可滚动项数量。",
         api=["bool captured, has_focus", "uint32_t scroll_count",
              "wy_component focus_component", "uint64_t focus_key"]),
    dict(id="wenyi::client::PageScrollState", cat="C++ Client · App Pages", display="PageScrollState",
         en="Captured scrollable state entry: component, offset, max offset and debug key/name.",
         zh="已捕获的可滚动状态条目：组件、偏移、最大偏移与调试键/名称。",
         api=["bool resolved", "wy_component component", "double offset, max_offset",
              "uint64_t key", "std::string name"]),
    dict(id="wenyi::client::Page", cat="C++ Client · App Pages", display="Page",
         en="Borrowed page handle: root, route, params, window, loaders, error boundary and view state.",
         zh="页面借用句柄：根节点、路由、参数、窗口、加载器、错误边界与视图状态。",
         api=["id()", "valid()", "root()", "route()", "param()", "window()",
              "load_complete()", "load_retry()", "load_state()", "retry()",
              "boundary_info()", "capture_view_state()", "restore_view_state()",
              "view_state()", "scroll_state()"]),
    dict(id="wenyi::client::Route", cat="C++ Client · App Pages", display="Route",
         en="Borrowed route handle: unregister, loader registration and page error boundary.",
         zh="路由借用句柄：注销、加载器注册与页面错误边界。",
         api=["id()", "valid()", "unregister()", "set_loader()", "set_error_boundary()"]),
    dict(id="wenyi::client::Router", cat="C++ Client · App Pages", display="Router",
         en="App-level router view: routes, navigation stacks, modals, restore and page lookup.",
         zh="应用级路由视图：路由、导航栈、模态、恢复与页面查找。",
         api=["register_route()", "unregister_route()", "navigate()", "navigate_path()",
              "replace()", "push_modal()", "pop_modal()", "back()", "forward()",
              "current()", "stack_size()", "stack_at()", "restore()"]),
    dict(id="wenyi::client::WindowRouter", cat="C++ Client · App Pages", display="WindowRouter",
         en="Per-window router view with independent stacks and modal history.",
         zh="拥有独立导航栈与模态历史的按窗口路由视图。",
         api=["register_route()", "unregister_route()", "navigate()", "navigate_path()",
              "replace()", "push_modal()", "pop_modal()", "back()", "forward()",
              "current()", "stack_size()", "stack_at()", "restore()"]),
    # C++ Client · App Windows & Tasks
    dict(id="wenyi::client::AppWindowState", cat="C++ Client · App Windows & Tasks",
         display="AppWindowState",
         en="Runtime window state: open or close requested.",
         zh="运行时窗口状态：打开或已请求关闭。",
         api=["kOpen", "kCloseRequested"]),
    dict(id="wenyi::client::AppWindowDesc", cat="C++ Client · App Windows & Tasks",
         display="AppWindowDesc",
         en="Runtime window registration descriptor: id, parent, modal, native window and name.",
         zh="运行时窗口注册描述：ID、父窗口、模态、原生窗口与名称。",
         api=["uint64_t id", "AppWindowId parent", "bool modal",
              "wy_window* native_window", "std::string name"]),
    dict(id="wenyi::client::AppWindowInfo", cat="C++ Client · App Windows & Tasks",
         display="AppWindowInfo",
         en="Runtime window metadata snapshot: state, relations, focus/close metadata and forwarding counters.",
         zh="运行时窗口元数据快照：状态、关系、焦点/关闭元数据与转发计数。",
         api=["AppWindowState state", "AppWindowId window, parent", "bool modal, focused, native_attached",
              "uint32_t page_stack_size, page_stack_index",
              "uint64_t focus_requests, close_requests",
              "uint64_t native_parent_forwards, native_modal_forwards"]),
    dict(id="wenyi::client::AppWindow", cat="C++ Client · App Windows & Tasks", display="AppWindow",
         en="Borrowed runtime window handle: info, lifecycle, native association, parent/modal and router.",
         zh="运行时窗口借用句柄：信息、生命周期、原生关联、父/模态关系与路由。",
         api=["id()", "valid()", "info()", "unregister()", "set_native()",
              "set_native_handle()", "set_parent()", "request_focus()", "request_close()",
              "cancel_close()", "sync_native()", "router()"]),
    dict(id="wenyi::client::WindowRegistry", cat="C++ Client · App Windows & Tasks",
         display="WindowRegistry",
         en="Runtime window registry view: register, unregister, count, index and lookup.",
         zh="运行时窗口注册表视图：注册、注销、计数、索引与查找。",
         api=["register_window()", "unregister()", "count()", "at()", "find()"]),
    dict(id="wenyi::client::MessageSubscription", cat="C++ Client · App Windows & Tasks",
         display="MessageSubscription",
         en="RAII message/request subscription; reset unsubscribes on the owner thread.",
         zh="消息/请求订阅 RAII 封装；reset 在所有者线程取消订阅。",
         api=["id()", "active()", "reset()"]),
    dict(id="wenyi::client::MessageBus", cat="C++ Client · App Windows & Tasks", display="MessageBus",
         en="Typed in-process message bus view: send/broadcast, subscriptions, pump and request/reply.",
         zh="类型化进程内消息总线视图：发送/广播、订阅、泵送与请求/回复。",
         api=["send()", "broadcast()", "subscribe()", "unsubscribe()", "pump()",
              "request()", "reply()", "cancel_request()", "subscribe_requests()"]),
    dict(id="wenyi::client::TaskQueue", cat="C++ Client · App Windows & Tasks", display="TaskQueue",
         en="Owner-thread task queue view: app/window/page tasks, delays, cancellation, pump and clock injection.",
         zh="所有者线程任务队列视图：应用/窗口/页面任务、延迟、取消、泵送与时钟注入。",
         api=["post()", "post_for_window()", "post_after()", "post_for_page()", "cancel()",
              "pump()", "now_ns()", "set_clock()", "clear_clock()"]),
    # C++ Client · Diagnostics
    dict(id="wenyi::client::CapturedImage", cat="C++ Client · Diagnostics", display="CapturedImage",
         en="RAII captured RGBA image with dimension/stride access, pixel data accessor and BMP save.",
         zh="保留 RGBA 截图 RAII 封装，提供尺寸/步长访问、像素数据访问与 BMP 保存。",
         api=["valid()", "reset()", "width()", "height()", "stride()", "data()",
              "save_bmp()", "native_handle()"]),
    dict(id="wenyi::client::Diagnostics", cat="C++ Client · Diagnostics", display="Diagnostics",
         en="Optional thin wrapper over the separate 54-function diagnostics tier: dumps, captures, injection, snapshots, automation, waits, debug commands, replay, diffs, bundles, redaction and crash context.",
         zh="独立 54 函数诊断层的可选轻量封装：转储、截图、输入注入、快照、自动化、等待、调试命令、回放、差异、诊断包、脱敏与崩溃上下文。",
         api=["schema_version()", "info_json()", "dump_tree()",
              "dump_font_provider()", "dump_display_list()", "dump_a11y()", "dump_events()",
              "capture()", "capture_bmp()", "replay_events()", "inject_pointer()",
              "inject_pointer_ex()",
              "inject_key()", "inject_text()", "inject_text_editing()",
              "inject_text_candidates()", "inject_file_drop()", "inject_wheel()",
              "clear_events()", "set_debug_flags()", "get_debug_flags()",
              "context_snapshot_json()", "context_hit_test_json()", "app_snapshot_json()",
              "app_snapshot_json_ex()", "context_automation_query_json()",
              "context_automation_invoke_json()", "context_wait_for()", "app_wait_for()",
              "context_debug_command_json()", "app_debug_command_json()",
              "context_replay_jsonl()", "diagnostics_diff_json()", "image_diff_json()",
              "diagnostics_bmp_diff_json()", "stack_json()", "error_context_json()",
              "bundle_write()", "set_redaction_mode()", "get_redaction_mode()",
              "set_value_sensitivity()", "install_crash_handler()",
              "uninstall_crash_handler()", "crash_context_json()"]),
    # C++ UI · Options
    dict(id="wenyi::ui::ControlSize", cat="C++ UI · Options", display="ControlSize",
         en="Local control size preset: small, medium or large.", zh="本地控件尺寸预设：小、中、大。",
         api=["kSmall", "kMedium", "kLarge"]),
    dict(id="wenyi::ui::ButtonVariant", cat="C++ UI · Options", display="ButtonVariant",
         en="Local button visual variant: solid, soft, outline or ghost.",
         zh="本地按钮视觉变体：实心、柔和、描边或幽灵。",
         api=["kSolid", "kSoft", "kOutline", "kGhost"]),
    dict(id="wenyi::ui::TextRole", cat="C++ UI · Options", display="TextRole",
         en="Text role preset: caption, body, title or display.",
         zh="文本角色预设：说明、正文、标题或展示。",
         api=["kCaption", "kBody", "kTitle", "kDisplay"]),
]

# Public namespace-scope helpers outside namespace detail. These are not
# classes, so they get dedicated catalog entries instead of a type page.
FREE_FUNCTIONS = [
    dict(id="wenyi::ui::form_row_style", cat="C++ UI · Form", display="form_row_style()",
         en="Builds the plain browser-like form row style for a control state.",
         zh="为控件状态构建朴素浏览器风格的表单行样式。",
         api=["client::Style form_row_style(bool checked, bool radio, "
              "ControlSize size = ControlSize::kMedium)"], demo=False),
    dict(id="wenyi::ui::form_label_style", cat="C++ UI · Form", display="form_label_style()",
         en="Returns the form label text style for a control size.",
         zh="返回指定控件尺寸的表单标签文本样式。",
         api=["client::TextStyle form_label_style(ControlSize size)"], demo=False),
    dict(id="wenyi::ui::apply_form_state_styles", cat="C++ UI · Form",
         display="apply_form_state_styles()",
         en="Applies hover, pressed, focus and disabled state styles to a form control.",
         zh="为表单控件应用悬停、按下、焦点与禁用状态样式。",
         api=["void apply_form_state_styles(Element& element, const client::Style& base)"],
         demo=False),
]


def build_entries() -> list[dict]:
    surface_classes, surface_enums, surface_free = coverage.parse_public_surface()
    metadata_types = {item["id"] for item in CLASSES}
    missing_types = sorted((set(surface_classes) | surface_enums) - metadata_types)
    if missing_types:
        raise SystemExit("public C++ types without catalog metadata: " + ", ".join(missing_types))

    by_id = {item["id"]: item for item in CLASSES}
    for full, info in surface_classes.items():
        item = by_id[full]
        existing = "\n".join(item["api"])
        missing = [
            method for method in sorted(info["methods"]) if not coverage.contains_method(existing, method)
        ]
        for method in missing:
            item["api"].append(method + "()")

    metadata_free = metadata_types | {item["id"] for item in FREE_FUNCTIONS}
    missing_free = sorted(surface_free - metadata_free)
    if missing_free:
        raise SystemExit(
            "public C++ free functions without catalog metadata: " + ", ".join(missing_free)
        )

    entries: list[dict] = [
        dict(
            id="overview",
            cat="Overview",
            display="wenyi API browser",
            en=(
                "This demo is built only from wenyi::client values and wenyi::ui components. "
                "The left sidebar is a native ScrollView of categorized Button entries; the right "
                "pane is a native ScrollView. "
                "Select any C ABI export, client type or UI component to read its summary, "
                "signature list and, where appropriate, a live native demo."
            ),
            zh=(
                "本演示只使用 wenyi::client 值类型与 wenyi::ui 组件构建。左侧是由分类 Button 条目组成的原生 "
                "ScrollView，右侧是原生 ScrollView。"
                "选择任意 C ABI 导出、客户端类型或 UI 组件，即可查看说明、签名列表，"
                "以及在适用时提供的原生实时演示。"
            ),
            api=["Application::create -> create_window -> run", "wenyi::client thin C ABI wrapper",
                 "wenyi::ui composable retained components", "No raw nodes, no SDL/Win32, no custom drawing"],
            demo=False,
        )
    ]

    for tier, path in HEADERS:
        for function in parse_functions(path):
            name = function["name"]
            category = category_for(name, tier)
            curated = ABI_SUMMARIES.get(name)
            if (tier == "app_runtime" or name in NEW_DIAGNOSTICS_EXPORTS) and curated is None:
                raise SystemExit(
                    f"missing curated bilingual summary for {tier} export: {name}"
                )
            if curated is not None:
                summary_en, summary_zh = curated
            else:
                comment = function["comment"].strip()
                summary_en = comment if comment else english_hint(name)
                if name == "wy_abi_query":
                    summary_en = "Queries the linked ABI identity and content registry."
                summary_zh = chinese_hint(name)
            entries.append(
                dict(
                    id=name,
                    cat=category,
                    display=name,
                    en=summary_en,
                    zh=summary_zh,
                    api=[function["signature"]],
                    demo=name in ABI_DEMO_IDS,
                )
            )

    for item in CLASSES:
        entries.append(
            dict(
                id=item["id"],
                cat=item["cat"],
                display=item["display"],
                en=item["en"],
                zh=item["zh"],
                api=item["api"],
                demo=item.get("demo", False),
            )
        )

    for item in FREE_FUNCTIONS:
        entries.append(
            dict(
                id=item["id"],
                cat=item["cat"],
                display=item["display"],
                en=item["en"],
                zh=item["zh"],
                api=item["api"],
                demo=item["demo"],
            )
        )

    order = {name: index for index, name in enumerate(CATEGORY_ORDER)}
    entries.sort(key=lambda entry: order[entry["cat"]])
    return entries


def main() -> int:
    entries = build_entries()
    ids = set()
    for entry in entries:
        if entry["id"] in ids:
            raise SystemExit(f"duplicate catalog id: {entry['id']}")
        ids.add(entry["id"])

    lines = [
        "// SPDX-FileCopyrightText: 2026 dingtongbin",
        "// SPDX-License-Identifier: Apache-2.0",
        "//",
        "// Generated by tools/generate_demo_api_catalog.py. Do not edit by hand.",
        "// Static inventory of every public C ABI export and public C++ client/UI",
        "// declaration. `api` is newline separated for compact static storage.",
        "#pragma once",
        "",
        "namespace wenyi_demo {",
        "",
        "struct ApiEntry {",
        "  const char* id;",
        "  const char* category;",
        "  const char* display;",
        "  const char* summary_en;",
        "  const char* summary_zh;",
        "  const char* api;",
        "  bool demo;",
        "};",
        "",
        "struct ApiCategory {",
        "  const char* name;",
        "  const char* title_en;",
        "  const char* title_zh;",
        "  const char* summary_en;",
        "  const char* summary_zh;",
        "};",
        "",
        f"inline constexpr ApiCategory kApiCategories[] = {{  // {len(CATEGORY_ORDER)} categories",
    ]
    for category in CATEGORY_ORDER:
        info = CATEGORY_INFO[category]
        lines.append(
            "    {"
            + ", ".join(
                [
                    cpp_string(category),
                    cpp_string(info[0]),
                    cpp_string(info[1]),
                    cpp_string(info[2]),
                    cpp_string(info[3]),
                ]
            )
            + "},"
        )
    lines.extend(
        [
            "};",
            "",
            f"inline constexpr unsigned kApiCategoryCount = {len(CATEGORY_ORDER)};",
            "",
            f"inline constexpr ApiEntry kApiEntries[] = {{  // {len(entries)} entries",
        ]
    )
    for entry in entries:
        api_text = "\n".join(entry["api"])
        lines.append(
            "    {"
            + ", ".join(
                [
                    cpp_string(entry["id"]),
                    cpp_string(entry["cat"]),
                    cpp_string(entry["display"]),
                    cpp_string(entry["en"]),
                    cpp_string(entry["zh"]),
                    cpp_string(api_text),
                    "true" if entry["demo"] else "false",
                ]
            )
            + "},"
        )
    lines.extend(
        [
            "};",
            "",
            f"inline constexpr unsigned kApiEntryCount = {len(entries)};",
            "",
            "}  // namespace wenyi_demo",
            "",
        ]
    )
    OUTPUT.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    formatter = shutil.which("clang-format")
    if formatter is not None:
        subprocess.run([formatter, "-i", str(OUTPUT)], check=True)
    else:
        print("clang-format not found; generated catalog may need manual formatting")

    from collections import Counter

    counts = Counter(entry["cat"] for entry in entries)
    print(f"wrote {OUTPUT.relative_to(ROOT)}: {len(entries)} entries")
    for category in CATEGORY_ORDER:
        print(f"  {category}: {counts[category]}")
    print(f"  demoable: {sum(1 for entry in entries if entry['demo'])}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
