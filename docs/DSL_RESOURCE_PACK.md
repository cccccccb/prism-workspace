# DSL 只读资源包与内嵌来源

日期：2026-10-10。D6c 当前开发契约；实现/验收状态见执行计划。不增加产品、SDK、
语法、资源格式或 ABI 版本号，也不读取历史格式。

## 1. 容器与索引

`.prismres` 是未压缩容器。当前布局为 56 字节头部、UTF-8 JSON 索引、顺序 payload。

| 头部偏移 | 长度 | 内容 |
| --- | --- | --- |
| 0 | 8 | ASCII `PRISMRES` |
| 8 | 8 | little-endian 无符号索引字节数 |
| 16 | 8 | little-endian 无符号整个包字节数 |
| 24 | 32 | 索引原始字节 SHA256 |

索引只接受 `entries`、`directories` 两个数组。JSON 在边界解析成 typed DTO；拒绝重复
key、未知/缺失字段、超过 32 层的嵌套、非法 UTF-8、负数、浮点偏移和整数溢出。

```json
{
  "entries": [
    {"path":"ui/Main.prism","kind":"text","media_type":"text/x-prism",
     "offset":0,"size":100,"sha256":"<64 个小写十六进制字符>"}
  ],
  "directories": [
    {"path":"ui","entry":"ui/Main.prism"}
  ]
}
```

示例的 size/hash 是说明值，实际由打包器计算。offset 相对于 payload 起点，不是文件
绝对偏移或指针。条目按规范路径排序、连续排列；拒绝重复、重叠、空洞、越界、末尾
多余数据，以及同一路径既作为文件又作为其他文件父目录的冲突。空二进制条目允许。
路径不接受 `..`、绝对路径、NUL、编码分隔符；索引自身也不接受 `./` 等非规范写法。

当前种类与媒体：text 对应 text/x-prism 或 application/json；binary 对应
application/octet-stream；image 对应 image/png。声明不是解码证明。读取 DSL/manifest
要求 text；typed 图片属性还核对 image/png 声明和 PNG 头，再交给既有异步完整解码。
目录/内存文件来源没有包声明时，继续由注册的目标契约分类，保持同一开发契约。

默认上限：索引 1 MiB、8192 条目、1024 个目录入口、包总计 256 MiB。text 单项最多
1 MiB、image 单项最多 16 MiB；具体消费者仍可要求更小额度。Reader/Builder 接受更小
的 ResourcePackLimits，不能放大上述硬上限。

## 2. 读取、身份与生命周期

ResourcePackProvider::OpenFile 和 Embed 共用头部/索引/条目解析器。

- 文件包只保留只读 FD 与索引，按请求 pread，不整包加载；读取前后核对 inode、大小、
  时间和 FD 路径，修改、移动、删除或替换后拒绝继续读取。拒绝 symlink 末端及非普通文件。
- 内嵌来源先检查总尺寸，再复制到独立不可变存储；调用方随后可释放原数组。当前不是
  mmap/借用裸指针或零拷贝接口。SourceLease 保存独立条目字节，Provider 销毁不影响它。
- 打开包时校验索引摘要、布局和声明；每次读取核对条目 SHA256。未读取条目的 payload
  不在启动时扫描；VerifyAll/工具 verify 显式检查全部条目及文本编码。
- 索引摘要是容器内容身份，覆盖所有条目预期摘要、路径、种类、媒体和目录入口。它不是
  签名、可信发行证明或完整 payload 已验证的声明。来源实例仍隔离进程内缓存。
- SourceBlob/内容锁保留声明和容器身份，ResourceRef 缓存身份加入容器摘要。未改动某张
  图片的字节但更改包声明/其他索引条目，也会失效容器身份。目录/普通内存来源记录明确
  的空 metadata，不提供旧 lock JSON 兼容分支。
- 编译阶段不创建 ResourceId/GPU 对象。Reader/Builder 在阶段和分块 IO 边界检查取消。
  内嵌包存储和离线 Builder 的输入/输出由调用方持有；D7 接入加载任务时仍需显式预留
  这些来源创建成本，不能把按条目读取的额度当作整个 Provider 的内存额度。

## 3. 明确目录入口与短 authority

`directories` 将 provider-relative 的目录映射到其内部一个明确条目。目标必须存在，
且处于该目录内。ResourceContext 在所属模块的 mount 根查找这个入口：

```prism
import "res://org.example.widgets" as Widgets;
import resource "res://org.example.widgets/cover.png" as Cover;
```

无斜线的 URI 只访问明确入口；不扫描文件系统、不按扩展名猜入口。无入口则 Missing，
未知 authority/未声明直接依赖仍拒绝；空路径的 `res://authority/` 仍非法。返回路径再次
核对 mount 和模块根。一般目录/MemorySourceProvider 默认没有目录入口。

## 4. SDK 接入示例

```cpp
auto provider = ResourcePackProvider::OpenFile(
    {"widgets-pack"}, "/absolute/path/widgets.prismres");
ModuleIndexBuilder builder(StandardDslCatalog());
builder.AddProvider(provider);
builder.AddSourceModule(provider->Id(), "widgets/prism.module.json");
auto index = builder.Freeze();
// ResolveModules → Bind → Expand → Prepared → owner 继续使用同一套链路。

// 内嵌数组/链接资源的 bytes 是带长度的 string_view，允许 NUL。
auto embedded = ResourcePackProvider::Embed({"embedded-widgets"}, bytes);
```

不自动加载 `.so`、不增加会话权限、不在线下载模块。生产 Host 选择包文件/内嵌来源及
统一应用入口属于 D7；本步提供可独立使用的来源与工具。

## 5. 离线工具

`prism-resource-pack` 使用与 Reader 相同的库。spec 显式列出输入，不遍历 root 猜测类型。

```json
{
  "files": [
    {"path":"ui/Main.prism","source":"ui/Main.prism",
     "kind":"text","media_type":"text/x-prism"},
    {"path":"assets/cover.png","source":"assets/cover.png",
     "kind":"image","media_type":"image/png"}
  ],
  "directories": [{"path":"ui","entry":"ui/Main.prism"}]
}
```

```sh
prism-resource-pack build /absolute/input/root /absolute/spec.json /absolute/output.prismres
prism-resource-pack verify /absolute/output.prismres
```

输入从已打开的 DirectorySourceProvider 根读取，拒绝越界和 symlink。输出按规范路径
排序，计算偏移/大小/hash，确定性生成；发布前 VerifyAll。输出写同目录独占临时文件，
完成后发布新名称；已存在目标拒绝覆盖，失败清理临时文件。不生成 C/C++ 源码、不把
测试/probe 打进生产包。当前 WSL 交叉产物是 ARM64 工具，仅在 Pi 有界测试运行；
不在 WSL 执行目标 ELF。应用、主题和 motion 的统一 CPU 检查见
[作者工具](DSL_AUTHOR_TOOLS.md)；资源包不替代应用包或业务模块构建。

## 6. 验收范围

覆盖文件/内嵌一致性、包内模块和资源 import、短 authority、内容锁与来源生命周期、
布局/路径/声明/摘要/整数/限额/取消、文件变化、工具生成/验证/拒绝覆盖和失败清理。
属于 CPU/来源/编译/工具验证，不代表 Wayland、GPU、视觉、零拷贝或动画 FPS 通过。
