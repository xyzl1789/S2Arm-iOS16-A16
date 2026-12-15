# 给 AI 代理的说明（S2Arm）

## iOS 16.3 兼容目标

- 保留独立检查壳。用 `make -n ios16` 检查参数，在 Mac 上用 `make ios16` 生成未签名的 `build/ios16/S2ArmCheck.app`。
- 在安装 Xcode、Metal 组件、Bash 5、.NET 10、CMake、Meson 和 Ninja 的 Mac 上，用 `make ios S2A_IOS_COMPAT_MIN=16.3 S2A_CS=1 IOS_BUNDLE=com.xyzl.s2arm.host16` 验证只读宿主链接。输出为 `build/host16/ios/S2Arm.app`，入口只打开目录和 Metal 检查。未指定兼容参数时保留原版宿主。
- 在同一台 Mac 上用 `make ios S2A_IOS_COMPAT_MIN=16.3 S2A_FULL_HOST16=1 S2A_CS=1 IOS_BUNDLE=com.xyzl.s2arm.full16` 编译实验性完整宿主。运行 `python3 tests/ios16_link_map.py build/full16/ios/host.map --full` 检查入口与服务来源，运行 `bash ios/compat16/ci_archive.sh full` 临时签名并回读。`python3 ios/compat16/tests/t_host_modes.py` 只检查构建配置。
- `ios16-a16` 分支的 `.github/workflows/ios16.yml` 使用带 Metal 4 头文件的 Xcode，分别构建检查壳、只读宿主和完整宿主。通过校验的 IPA 和校验值在运行摘要和 Artifacts 中保留 30 天。完整宿主的产物名是 `S2Arm-Full-iOS16`。三者共用 Catalogue、GameTile 和 C 桥接，只有完整宿主使用 `S2ASceneDelegate` 登记 Play。签名安装后从空库导入自己的 `.s2arm`，按提示放入配套数据、解包、启动，核对首帧、实际游戏画面和退出。勿提交游戏资产、密钥、存档或截图。
- Mac 构建 NVN 真机回归用 `make -C graphics/nvn ios-m3-test IPHONEOS_DEPLOYMENT_TARGET=16.3 OUT="$PWD/build/nvn/ios16"`。给 `build/nvn/ios16/ios/t_nvn_m3` 签测试签名后，在 A16 分别运行 `./t_nvn_m3 --child 1`（不设 NXGAL_BE，自动选路）、`T_M3_ENC=1 ./t_nvn_m3`（旧系统回退直接编码）和 `T_GPUPROF=1 ./t_nvn_m3`。核对宿主判据、七种纹理、外部事件、离屏层提交与取图。另跑 `graphics/nvn/tests/t_nvn_legacy_upload.m`，预期双采样 64 字节一致。上述测试均使用合成数据。
- 检查壳或只读宿主签名安装后在「游戏库」搜索名称或编号、刷新，切到「Metal 检查」点右上角按钮，预期读回 42 且预览为绿色。此用例不验证游戏和多队列资源复用。
- 已配置 iPhoneOS SDK 的本机可用 `clang -arch arm64 -mios-version-min=16.3 -fobjc-arc -fblocks -Werror -Wunguarded-availability -fsyntax-only ios/compat16/Main.m ios/compat16/Probe.m` 做静态检查。同步用例为 `graphics/nvn/tests/t_addr_compat.c`，定义 `S2A_TEST_PTHREAD_WAIT=1` 可强制条件变量分支。

- 本机独立测试用 `clang -arch arm64 -mios-version-min=16.3 -O2 -Wall -Werror`。跨文件交接加 `-DS2A_TEST_CROSS_FILE=1 graphics/nvn/tests/t_addr_compat.c graphics/nvn/tests/addr_compat/waker.c -o build/wait16`。GPU 检查加 `-fobjc-arc -fblocks graphics/metal/tests/t_legacy_resources.m -framework Foundation -framework Metal -o build/gpu16`。先建 build 目录，每次链接后使用允许访问 Metal 的测试签名，在真机上分别限时运行两个用例。预期交接 4000 轮，GPU 读回 42 至 73。

- 真机校验宿主离线出图时，把上面的 GPU 测试源换成 `graphics/metal/tests/t_ios16_present.m`，输出为 `build/present16`。使用同一份只读宿主 IPA 解出的 `Payload/S2Arm.app`，签名后运行 `build/present16 Payload/S2Arm.app/Probe.metallib Payload/S2Arm.app/gal_helpers/m3`。预期载入 Probe 和 10 个辅助库，四轮交替输入 41、40 时依次读回 42、41，GAL 采样前后每张 96×28 纹理应全绿、全红交替出现。此测试不经过屏幕合成，应用内预览仍需单独验证。

- 真机验证画布的命令为 `clang -arch arm64 -mios-version-min=16.3 -O2 -Wall -Wextra -Werror -fobjc-arc -fblocks ios/compat16/tests/t_probe_layer.m ios/compat16/Probe.m -framework UIKit -framework Foundation -framework QuartzCore -framework Metal -o build/probe16`。给测试程序签名，旁边放同版 `Probe.metallib`，运行 `sh ios/compat16/tests/check_probe_layer.sh ./build/probe16`。连续两次应读回 42，检查脚本也会捕获系统输出的提交后取纹理警告。

- 同一画布程序加 `-DS2A_READONLY_HOST16=1` 测只读宿主。按下方 `gal-session-test` 链接 `LibcppAbort.c`、GAL、DSX 及各框架。程序旁放同一 IPA 的 `Probe.metallib` 和整个 `gal_helpers/m3` 目录，运行前取消 `NXGAL_HELPER_DIR` 和 `NXGAL_M3_RUNTIME`。预期后台队列连续两次读回 42，GAL 定格图的 2688 个像素全部通过。iOS 16.3–17 还应显示「完整 GAL 离屏 3072/3072」，无辅助库现编，每轮结束后普通初始化仍返回 -2。用上面的 GPU 检查参数编译 `graphics/metal/tests/t_gal_present16.m`，以该出图库文件为唯一参数，验证裁切、翻转、边界钳位、最近邻放大和纹理释放。宿主应显示双队列出图完成。测试覆盖同一命令缓冲和独立队列顺序提交的 SDR 出图，不覆盖完整游戏渲染器。

- 用同一组 GPU 参数编译 `graphics/metal/tests/t_gal_legacy_context.m`，签名后在 iOS 16.3–17 运行。预期选择后端 2，32 轮读回共 131072 字节一致，登记表归零。用例直接调用核心共用的选择、队列和登记函数，不链接完整 GAL。完整库实验仍需显式 `NXGAL_M3_RUNTIME=1`，已验证初始化、直接绑定拷贝和局部清屏，未接通游戏绘制。

- `ios/compat16/tests/t_gal_session.c` 是单独进程的完整库回归。在 Mac 完成同版只读宿主构建后执行 `make -f ios/compat16/Makefile gal-session-test`，给 `build/ios16/gal-session` 签名后在 iOS 16.3–17 运行。把同版宿主的 `gal_helpers/m3` 放在程序旁的同名子目录中，或将 `NXGAL_HELPER_DIR` 指向该 `m3` 目录。测试先验证默认关闭，再仅在测试进程启用实验后端。每个进程执行两次会话，复用同一设备，合计 32 轮拷贝读回 131072 字节，两次检查 64×32 的两个颜色附件和深度附件，均应零错误。每轮还将 2×2 的 RGBA8 色阶图水平翻转并放大至 4×4，最近邻和线性采样各核 16 个像素。把测试中附件 1 的掩码从 5 改成 15，预期首轮仅附件 1 的 19×11 个像素不符。另可用相同库和框架，以 `-fobjc-arc` 编译 `graphics/metal/tests/t_m3enc.m`，在真机用 `NXGAL_M3_RUNTIME=1 ./t_m3enc --child mtl3 ./m3.bin` 单跑 Metal 3 分支，包含未绑定程序时绘制会跳过的检查。

- `graphics/metal/tests/t_m3pso.m` 用完整会话同一组库和框架，开启 `-fobjc-arc` 编译。iOS 测试用系统 Metal 编译固定的测试着色器。分别以 `NXGAL_M3_RUNTIME=1 ./t_m3pso --child 模式名` 启动，`m3`、`m3async`、`m3stride`、`m3ds` 分别验证同步管线、异步管线、16→24→16 字节的步长切换、三种深度模板附件下的颜色输出。iOS 16 需要两条固定步长管线，iOS 17 起用一条动态步长管线。`m3ds` 直接调用 Metal 编码器，每种附件检查 4096 个像素。`m3direct` 走 `nxgal_draw`，用同一缓冲的 16 字节偏移画出左红右绿各 2048 个像素。检查两次通道读取登记，再将第二次绑定的有效长度缩至 63 字节，末顶点缺一字节时应跳过，不覆盖左半区。另分别设 `NXGAL_NO_MIRROR=1` 和 `NXGAL_NO_PRELOAD=1` 复测。

- `m3indexed` 用 `nxgal_draw_indexed` 在同一张 64×64 图上画四条色带。依次检查高字节非零的 16 位和 32 位索引、8 位索引、GPU 拷贝后从非四字节对齐位置读取的 16 位索引。四次绘制复用一条三角形列表管线。索引起点、绑定长度和加上基顶点后的范围越界时不得提交。把第二次调用的基顶点改为 `bias[k] - 3`，预期仅第二条色带的 1024 个像素出错。GPU 刚写过且 CPU 侧拿不到当前内容时会同步读回，尚未评估游戏负载下的开销。

- `m3storage` 用同一个参数位置分别传入顶点和片元阶段的只读存储缓冲，绑定号为 7 和 9。长度表在反射中合并，在编码时按阶段分开，入口第 24 号缓冲与集内间接地址应指向同一张表。蓝通道为顶点绑定字节数加两倍片元绑定字节数，三条色带应分别为 68、64、60。第四条设置写标志，应跳过并保留黑底。每条校验 1024 个像素。负对照可把片元的长度表换成顶点表，预期前三条各错 1024 个像素。只覆盖单个只读绑定，未覆盖数组和写入。

- `m3args` 用同一常量缓冲驱动顶点采样坐标和片元颜色。四条色带各 1024 个像素，依次检查左列红 96、更新常量后右列绿 64、换纹理后右列绿 224、缺采样器时保留黑底。读回前释放绑定资源。将顶点着色器的横向偏移改为 0，预期只有中间两条色带出错。仅验证二级参数缓冲的单个常量、纹理和采样器。

- `m3compute` 在计算集 0 绑定只读与可写 SSBO、UBO、普通纹理/采样器、SSBO 长度表、2D 存储图像、R8Uint 贴图缓冲和图像缓冲。64 个线程核对 SSBO 结果、64 个蓝色纹理像素及 64 个 R8 字节；负对照解绑 SSBO 输出后再次派发，原输出应完全不变。尚未覆盖计算 UBO 长度表、资源数组和共享内存溢出。
- `m3arrays` 在集 2 和集 4 共用绑定号 7，各用两个纹理和两个采样器。八条色带各 512 个像素，前四条依次验证独立集优先、替换第二张纹理、替换第二个采样器及解除独立集后回退。后四条分别传入过短的数组、空采样器和重叠、越界的槽位，均应保留黑色。将第二个采样器的更新从钳位改为重复寻址，预期只有第三条错 512 个像素。一次绘制的参数展开后最多 64 个元素，暂不支持图像和缓冲纹理数组。

- `m3window` 在 `m3args` 的四色带上裁出 48×24 区域，水平翻转后核对 1152 个 BGRA 像素，再以最近邻放大到 96×32 的离屏窗口，核对 3072 个 RGBA 像素，包括两侧各 16 列黑边。`m3layer` 另用未挂到系统窗口的 CAMetalLayer，先立即呈现一帧，再指定最短间隔 1/60 秒呈现一帧，分别等待队列排空，退出后在同进程换一张画布重开。检查统计和定格清零，第二轮两帧用坐标图，释放源后核对 1152 个点的行列和不透明度。画布提交计数不能证明屏幕实际显示的颜色。

- `graphics/metal/tests/t_present_hdr.m` 在 iOS 上按完整会话测试的库链接，另加 `-fobjc-arc -Iruntime/include -Wl,-export_dynamic graphics/nvn/gfx/nvn/nvn2.c`，签名后设 `NXGAL_M3_RUNTIME=1` 和同版 `NXGAL_HELPER_DIR`。测试用合成的 HDR 能力快照，核对 SDR 和 PQ 图层各自收到新提交、灰阶和彩色的 10 位离屏读回、切回 SDR。它不测面板亮度。`m3layer` 的负对照可将 `check_layer` 中第二帧的横向翻转关掉，第二轮坐标图应有 1152 个点不符。

你在为 S2Arm 开发：把 Switch 游戏零配置移植到 iPhone / Mac / 安卓 / 鸿蒙。动手前按顺序读：

1. [CONTRIBUTING.md](CONTRIBUTING.md)：如何贡献、分支、提交、安全规矩。
2. [docs/贡献指南.md](docs/贡献指南.md)：开发流程、代码风格、测试要求。
3. [docs/贡献者开发测试套件.md](docs/贡献者开发测试套件.md)：**四步闭环**——自查（一条命令出标准化报告）→ 自纠（按症状查 `docs/排查/` 手册）→ 自修 → 提 PR 与回报。
4. [skills/s2arm-rootfix/SKILL.md](skills/s2arm-rootfix/SKILL.md)：**修任何问题前先加载**——先量再猜、修机制不修症状、对齐 Ryujinx 真值、先红后绿、负对照、报射程；按症状再加载 `skills/gfx-triage/` 或 `skills/native-triage/`。
5. 改 `android/` 下的文件：再读 [android/AGENTS.md](android/AGENTS.md)（安卓只做直连、尽量不与 iOS 分叉）。

玩家操作原则（不做防御性拦截；适用于启动器、App、安装程序、更新器里所有面向玩家的流程）：
- 玩家主动发起的操作，只有**物理上做不下去**才停；停下时说人话，并给出下一步怎么办。
- 认得出的风险：在页面上讲清后果，让玩家确认后**继续做**，不替玩家拒绝。
- 认不出、拿不准的情况：直接做，日志里记一笔，不拦。
- 新加预检、门槛之前先问一句：「这是玩家能理解、能自己选的风险吗？」是，就改成讲清后果加确认；物理上做不下去，才允许挡。
- 外部 PR 评审照这条挑拦截：新加的「不让做」要么能证明物理上做不下去，要么改成讲清后果加确认。
- 合入门禁等维护方内部流程不在这条原则范围内。

必须遵守：
- 不直接推 `main`，只提 PR；只改 issue 写明的目录。
- **分支要短**：一个 PR 只做一件事，目标几小时内合入；做不完就拆成几个能各自验收的 PR。
- **main 红了先修 main**：你的合入弄红了 main，当轮修；修好前不往同一块堆新改动。
- **贡献者**提 PR 前跑 `bash tools/contrib_check.sh`，把摘要贴进 PR 描述（详见 [CONTRIBUTING.md](CONTRIBUTING.md) 验证改动章节）。
- 游戏文件、密钥、存档、资源包不进仓库、不进 PR / 评论。
- 通用层零专用配置：不写死游戏地址、不按函数名拦截游戏 SDK（例外只有两项：直连前端接管三类图形 API 取函数入口；直连档包装 gralloc 句柄导入 nvgr_import_nvrmsurface 这一个名字——调用方不查返回值、失败时把没写的输出当句柄用，宿主只能在这个导入上把输出置空，见 android/native/nvn/nvgr_import_guard.c）、未实现的服务一律报红，不返回成功兜底。
- 评论与 PR 用中文写清：问题、改动、实际验证、限制。
- 性能类改动给读数：先有全账再动手，能耗至少 3 局取中位并标热状态 / 充电，A/B 一次只差一个变量，读回 / 同步类以真机为准。读数格式用「期望 → 真结果」对位表。
- 踩到新坑或得到新的经验结论，写进 **PR 正文**（现象 → 根因 → 实验数据（期望 → 真结果，注明设备 / 包号或提交号 / 局数）→ 做法）或改动处的**代码注释**；只写客观事实，不写主观判断、感想和过程叙述，没有读数支撑的不写。不另建经验 / 复盘类文档：仓库不收这类内部过程文档。
