# Accelerad Next 中文说明

**0.4.1-preview · 非官方研究预览版 · Windows x64 · NVIDIA OptiX 9.1**

[English](README.md) · [测试说明](docs/TESTING.md) · [上游源码与许可](docs/PROVENANCE.md)

Accelerad Next 基于 [Accelerad](https://github.com/nljones/Accelerad) 0.8 alpha 的部分源码，迁移了显卡光线追踪、环境光计算和成像流程，保留了常用的命令行接口，并提供中文 Windows 查看器。本项目由社区独立维护，与上游团队及 NVIDIA 无官方隶属关系。

![通用书房场景的实际 GPU 渲染预览](docs/studio.png)

图中为自带书房示例。窗外有天空光和直射阳光，桌椅、墙面、玻璃和弧形物体用于检查遮挡、反射及阴影。预览图经过显示曝光调整，定量计算应读取线性 HDR。

## 0.4.1 更新

环境光聚类改用有界的 64 位整数累加，降低 GPU 线程执行顺序对固定种子结果的影响。渲染检查增加两个独立进程的书房图像逐像素对比。测试临时目录统一采用英文名称，以兼容不同 Windows 代码页。升级时请同时更新程序和两个 PTX 文件。

## 使用前先了解

- 当前实测设备为 NVIDIA GeForce RTX 5060 Laptop GPU，驱动 596.21。其他显卡和驱动组合需要分别确认。每个进程使用一张显卡。
- 这是源码仓库。编译完成后，复制整个 `release\AcceleradNext` 文件夹即可使用。运行便携版需要兼容的 NVIDIA 显卡和驱动，可独立于原版 Accelerad、Radiance、Qt、Python 和 CUDA Toolkit 运行。
- 启动检查、实际渲染和光度准确性是三个独立问题。预览版已完成通用示例的实际渲染测试。科研使用前仍需按目标场景验证结果。

## 从源码编译

安装 Visual Studio 2022 Build Tools 的 x64 C++ 工具和 Windows SDK、64 位 Python 3.11 或更高版本、含 NVRTC 的 [CUDA Toolkit 12.9](https://developer.nvidia.com/cuda-toolkit-archive)，并按 NVIDIA 的许可获取 [OptiX 9.1 头文件](https://github.com/NVIDIA/optix-dev)。请核对 `optix.h` 中 `OPTIX_VERSION` 为 `90100`。

在源码根目录打开 PowerShell，把下面三项改为本机实际位置。设置只对这次 PowerShell 会话有效。

```powershell
$env:OPTIX_INCLUDE = 'C:\SDK\OptiX-9.1\include'
$env:CUDA_INCLUDE = 'C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.9\include'
$env:NVRTC_BIN = 'C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.9\bin'
python -B -X utf8 tools/build.py --install
```

如未识别 MSVC，可用 `VCVARS64` 指定 `vcvars64.bat` 的完整路径。程序从 `CMakeLists.txt` 读取组件列表，用 MSVC 构建主机程序，用 NVRTC 生成两个 PTX 文件。首次编译及更换驱动后，显卡需要一些时间编译程序。

## 运行和查看结果

进入 `release\AcceleradNext`，可以双击以下三个文件。

| 文件 | 操作与结果 |
| --- | --- |
| `Check-GPU.cmd` | 检查可见显卡和加速结构，报告保存在 `diagnostics`。此步骤不发射射线 |
| `Render-Example.cmd` | 在显卡上渲染 960 × 540 书房示例，每次新建 `results\studio-…`，其中有 `studio.hdr`、`preview.bmp` 和 `gpu.log` |
| `Start.cmd` | 打开书房示例。在查看器中按 F5 开始，可拖入 .rad、.rif、.oct 或 .hdr |

检查 `gpu.log` 末尾的 `gpu-summary`。书房示例应显示 `submitted` 和 `completed` 均为 518400，且程序正常退出。只看到 `gpu-ready` 表示准备完成。查看器默认使用较低的导航采样量，和批量示例的出图参数有区别。

在窗口中左键拖动旋转、右键平移、滚轮缩放，W / A / S / D 移动，Q / E 升降。Home 复位，F 切换伪彩色，0 自动曝光，Esc 停止后续采样，F1 查看操作说明。曝光和伽马只影响屏幕预览。

## 常用命令和检查

`accelerad_rtrace` 用于批量射线和照度，`accelerad_rpict` 用于 HDR 成像，`accelerad_rcontrib` 按光源和方向统计贡献，`accelerad_rfluxmtx` 计算矩阵。`--device 0` 选择第一张显卡，`-g+` 启用 GPU，支持主机模式的命令可用 `-g-`。GPU 出错时不会自动切换到 CPU。手工重定向二进制文件时建议使用 cmd.exe，示例见[英文说明](README.md#command-line)。

在源码根目录运行以下命令。`check.py` 仅检查结构，`render_check.py` 会实际发射射线，检查辐亮度、辐照度、光源贡献、两种矩阵、两种成像和深度超限处理。`viewcheck.py` 检查界面和进程通信，测试报告位于 `out`。

```powershell
python -B -X utf8 tools/check.py
python -B -X utf8 tools/render_check.py --device 0
python -B -X utf8 tools/viewcheck.py
python -B -X utf8 tools/package.py
python -B -X utf8 tools/package.py --source
python -B -X utf8 tools/rebuild_check.py --render
```

## 限制

- 默认将显卡嵌套追踪深度设为 12。`--trace-depth N` 可选 1 至 31，和间接光反弹次数 `-ab`、反射深度 `-lr` 含义不同。过高的嵌套深度会增加显卡栈开销，可能导致首次发射射线失败。
- GPU 环境光插值、采样及直接光计算与主机算法存在差别。二次及更深层的间接光找不到可用缓存时，在条件允许的情况下补算一条余弦加权路径。暗部噪声、边缘漏光和局部偏差仍有可能出现。
- 网格编译、部分场景准备、光子生成和辅助工具仍由 CPU 处理。复杂材质、介质、光子图、第三方 CAL 与跨版本二进制文件的覆盖范围有限。未包含完整旧版 Qt 界面、远程 VCA、分布式渲染或 DAYSIM 专用构建。
- 仅使用可信场景。RIF 只读取支持的场景和视图声明，模型内命令限于支持的生成程序与简单管道。注意保留外部图像、网格、XML 等素材，优先用 `oconv -f`。若旧文件接口不识别路径，请尝试较短的英文路径。
- 保持两个 PTX 模块、可执行文件与 `lib` 来自同一构建。关闭程序后可清除 `cache`，下次会重新生成。

## 来源及鸣谢

原创部分的授权范围见 [LICENSE](LICENSE)。上游和移植部分继续保留 [Radiance 许可](License.txt)、[各组件声明](notices/)及原文件头。请同时阅读[来源记录](docs/PROVENANCE.md)。

This product includes Radiance software (http://radsite.lbl.gov/) developed by the Lawrence Berkeley National Laboratory (http://www.lbl.gov/).

Hilbert Curve implementation copyright 1998, Rice University
