# 直绘参考

此测试实现以提交 `29fd20238f30acbae7c5e728a1adcac92a2541ae` 的 DisplayListBuilder 为独立基础，保留逐命令绘制顺序。
仅为 B1/B2 的独立等价参考，不编入生产库或安装包，不属于产品兼容层。

窗口级任务投影迁移到 WM 后，参考中的旧专用 task slot 分组与 BuildOwnerTaskFrame 接口也已移除。
当前 Paint Scene/Graph 回归仅用通用 RenderNode presentation scope 与 SubtreePaint；测试辅助
代码不编入生产。移除前的参考另存于客户端任务窗口投影支持归档。

原始参考来源文件 SHA256：

- `prism/runtime/display_list_builder.cpp`: `b138f680fd45d1eefd43d349bc8cdd357ec4b0653b9bc6a4b123ca8dd1e8c5af`
- `prism/include/prism/runtime/display_list_builder.hpp`: `b6d6caabbbf05db32490004492c9d4d7cb11ca13d3499bdbd95adc2e19bdd98c`
