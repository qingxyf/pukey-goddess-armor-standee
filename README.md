# 《酒鬼女神的酒诡》盔甲架三款随机立牌 Mod v1.3.0

插件在酒吧大厅中用一块双面印刷的 2 cm 厚异形立牌替换盔甲架，内置 **3 款独立 3D 异形立牌**（1 摸肚子、2 马步招手、3 握拳全身扩展版）。目标在**红色圆凳左侧、墙上烛台右侧**。项目基于 Windows x64、C++17，已通过本机 Steam `2026-12-17` 构建版离线接口与模拟测试。

- [独立分享包](release/酒鬼女神的酒诡_立牌替换盔甲架_Mod.zip) 包含 `standee.asi`、`version.dll` 和 [使用说明](release/使用说明.txt)。
- [离线 3D 预览](preview.html) 可在浏览器本地打开，支持切换三款立牌（「1 摸肚子」「2 马步招手」「3 握拳全身」）、左右拖动旋转、「脚部」放大及「平时」「可互动」「瞄准」状态预览。
- 印刷图与模型：
  - 款式 1（摸肚子）：[standee_print.png](assets/standee_print.png)（1024×1536，190 点轮廓 / 1140 顶点 / 756 面）
  - 款式 2（马步招手）：[standee_print_1.png](assets/standee_print_1.png)（1280×1280，212 点轮廓 / 1272 顶点 / 844 面，蹲姿高度倍率 `0.88`）
  - 款式 3（握拳全身）：[standee_print_2.png](assets/standee_print_2.png)（1024×1536，190 点轮廓 / 1140 顶点 / 756 面，已补全全身与双脚）

## 三选一随机出现与每小局切换时机

- **首次进入大厅 / 关卡重载**：定位到 `SM_GothicKnight01` 后从三款立牌中均匀随机抽取一款（各 1/3 概率）生成对应 3D 轮廓与贴图。
- **每小局结束进入探索（随机判定发光奖励的同一时机）**：插件在 GameThread 上以纯只读方式观察 `UBCS_SearchModeSubsystem::IsInGamePhase()`（虚表 `+0x2E8`）、`CurrentCanSearchCount`（`+0x78`）和 `UBCS_MainGameSubsystem::CurrentRoundIndex`（`+0x26C`），不做任何代码 Hook。每当一小局对局结束进入 SearchMode（`IsInGamePhase` 由 `false -> true`、搜索次数重置增加或回合索引推进），无论原盔甲架当轮是否抽中发光奖励，插件都会重新随机三选一，并在同一 `UProceduralMeshComponent` 上原地热切换 3D 网格和当前发光状态对应的贴图（`SWITCH` / `REROLL`）。
- 探索期间调查房间物件导致剩余探索次数递减（如 `2 -> 1 -> 0`）**不会**触发重抽，避免看一半突然变图；若需固定某一款，可在 `standee.ini` 中将 `Variant` 设为 `1`、`2` 或 `3`（默认 `0` 为随机三选一）。

## 安装、验收和卸载

1. 保存并退出游戏。在 Steam 游戏安装目录下进入 `PUKEY_GODDESS_SHOT_TRICK\Binaries\Win64\`，此处应能看到 `PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe`。
2. 若已有能加载 ASI 的 `version.dll`，只替换 `standee.asi`。首次安装且没有加载器时，另放入压缩包中的 `version.dll`。不要覆盖其他 Mod 使用的加载器。
3. 正对红凳后方挂画的墙面，检查立牌是否正向展开、双脚分开、旁边没有悬空的剑。切回吧台视角时，立牌应因侧视而变窄，前景照常遮挡。检查外观无需开始新对局。
4. 卸载时退出游戏，移走 `standee.asi` 即可。可保留配置与日志。如果还有音乐 Mod 等在使用 `version.dll`，请保留加载器。

插件读写的配置和日志限于同目录下的 `standee.ini`、`standee.log`。插件本身不读写存档，不改写游戏 EXE 或 Paks。实际游戏进程仍按游戏自身逻辑处理存档。

## 局后互动

对局结束后，游戏有概率给原盔甲架分配奖励。原版提示亮起时，立牌的轮廓变为冰蓝色。瞄准后立牌进一步提亮，边缘变白。按游戏提示使用 **E**，原版提示清除后立牌恢复平时的亮度。没有抽到该位置时不会强制点亮。是否能按 E 以原版提示为准。

- 大厅中的 `BP_InteractObjectReward_C_9` 引用放置盔甲的 `StaticMeshActor_4`。原奖励对象、交互框、碰撞和输入绑定保持不变。插件只隐藏旧外观，新增的立牌网格不生成碰撞，避免挡住原版交互检测。
- 替换生效后约每 100 毫秒检查原组件和立牌的 `OverlayMaterial` 与各材质槽的覆盖材质。只响应原版 `Hint_SoulGlow` 和 `Focus_Glow` 对应的材质及其灰色、镜像变体。动态材质沿父级查找，聚焦优先。提示由独立印刷材质显示，游戏自身粒子效果仍由游戏控制。
- [亮度处理](src/print_lighting.h) 在初始化线程中用 Windows WIC 在内存生成普通与提示用的 PNG。普通状态按 sRGB 通道值缩放印刷和纸边，提示状态以浅蓝色突出纸边，聚焦时用原图。纹理只在需要时导入，缓存由立牌材质持有，每次复用先确认引用。游戏更新若更改提示资源或触发方式，需要再次验证识别结果。

## 固定摆放与替换逻辑

- **朝向**。大厅盔甲架偏航为 −25°，立牌使用固定局部角度 85°，正面法线的世界偏航为 60°，板面与挂画后墙平行。初始镜头和后续转动都不会改变摆放。相对原包围盒中心沿局部 X、Y 轴分别偏移 18、5 cm，避开墙角。按本机关卡数据，立牌中心水平坐标约为 (272.6, −413.0)，到原奖励框中心的水平距离约 14.5 cm。
- **配件**。盔甲和剑分别在交互物和布景子关卡。插件只处理同一世界、符合原资源名且水平距离不超过 110 cm、高差不超过 250 cm 的配件。替换失效时只恢复插件改过的隐藏标记。
- **组件生命周期**。在已注册、有渲染代理的目标上延迟创建组件，先上传第 0 节网格、绑定并读回动态材质和纹理，再调用 `FinishAddComponent`。启动期间创建返回空指针时保留原物件并延后重试。
- **可见性**。后续窗口消息中检查注册、场景代理、实际可见标志、局部包围盒有效位、顶点和索引数、变换、材质及上屏时间。新组件首次出现有效上屏记录后才隐藏原盔甲架，并按配置处理附近的配件。转开视线后不会因上屏时间停止更新而切回原物件。组件失效或代理丢失时尝试恢复原物件。上屏时间是引擎指标，无法判断最终画面亮度、遮挡或贴图内容，仍应以玩家画面验收。
- **尺寸**。底部接近原点时以原点为地面，避免包围盒余量把脚埋进地面。厚度补偿父组件缩放，默认世界厚度约 2 cm。
- **材质**。优先从大厅已加载的钥匙材质实例派生独立 MID，设置 `Texture`。原钥匙不变。找不到该模板或关闭 `PreferUnlit` 时以盔甲架 0 号槽为模板，写入 `Base Texture`、`Normal Texture` 和 `Base Color Tint`。
- **模型**。印刷图 1024 × 1536，白边约 8.5 像素。沿 190 点轮廓挤出 1140 个顶点和 756 个三角面。正面、背面及侧面按本机引擎 `GenerateBoxMesh` 的三角形方向生成。物理厚度与印刷白边宽度相互独立。

## 配置

首次加载会创建 `standee.ini`。已有配置保持原样，缺少的项目按默认值读取。修改 `[Standee]` 后重启游戏。

| 字段 | 默认 | 用途 |
| --- | --- | --- |
| PreferUnlit | 1 | 优先用不受光材质。设为 0 改用受光材质 |
| UnlitBrightness | 0.62 | 不受光材质的普通亮度，0.1 到 1，1 保持原图色值 |
| SyncInteractGlow | 1 | 跟随原版互动提示。设为 0 可单独关闭立牌亮度切换，E 键仍由游戏处理 |
| Brightness | 1.0 | 仅受光材质，0.1 到 5 |
| YawOffset | 0 | 在固定朝向上叠加水平角度，单位为度 |
| HeightScale | 1.0 | 原盔甲架高度的倍数，0.1 到 5 |
| ThicknessCm | 2.0 | 世界厚度，0.2 到 20 cm |
| OffsetX / OffsetY / OffsetZ | 0 | 盔甲架局部坐标偏移，单位为 cm |
| DoubleSidedPrint | 1 | 设为 0 时背面留白，纸边随亮度与提示同步变化 |
| HideSword | 1 | 替换成功后隐藏原配件，设为 0 则保留 |
| EnableLog | 1 | 在插件目录记录 standee.log，启动时重写 |

## 日志与诊断

| 关键字 | 含义与处理 |
| --- | --- |
| Ready | 插件已加载内嵌资源并解析所需接口。若无新日志，先检查插件路径、加载器和 EnableLog |
| FOUND / Preparing | 已定位场景实例。后续行记录世界坐标、材质、固定朝向和尺寸 |
| PENDING | 已构造组件，等候其他帧提供上屏证据 |
| WAIT | 保留原物件。持续面向目标数秒后再检查该行 |
| ACTIVE | 渲染代理、可见性、对齐、材质、网格和上屏时间通过检查，原盔甲架已隐藏 |
| Hid matching accessory | 已隐藏与该盔甲架配对的场景道具 |
| INTERACT | `hint` 为冰蓝提示，`focus` 为瞄准高亮，`ambient` 为恢复普通亮度。记录反映材质切换，不代表按键已触发或奖励已领取 |
| RESTORED | 原物件已重新显示，或原对象已离开场景 |
| REJECTED / ERROR | 准备或检查失败。保留当次日志以及游戏版本，便于进一步定位 |

`WAIT` 中 `reg` 的低两位应为 3，`proxy`、`visible`、`aligned`、`mesh`、`print` 依次表示代理、可见标志、变换匹配、网格节和贴图绑定。`last` 可能受非主视图渲染影响，不能单独作为替换依据。`screen` 与 `knightScreen` 分别是新旧组件的上屏时间，初值通常为 -1000。若画面异常，反馈这些行与当次截图即可。

## 构建与检查

需要 Visual Studio 2022 或 Build Tools、MSVC x64 与 Windows SDK。资源已内嵌，普通构建无需 Python 或 Node.js。

```bat
build.bat
build.bat test
build.bat test "E:\SteamLibrary\steamapps\common\PUKEY_GODDESS_SHOT_TRICK\PUKEY_GODDESS_SHOT_TRICK\Binaries\Win64\PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe"
```

- [build.bat](build.bat) 编译 [插件](src/standee_main.cpp) 和 [资源](src/standee_resource.rc)，将产物写到 `build` 并复制到 `release`。不会自动安装到游戏。
- [离线测试](tools/check.cpp) 将 ASI 作为数据文件加载，逐字节检查 ID 201、202、203，逐像素检查亮度与纸边颜色，再用模拟组件测试固定朝向、原交互框位置、无碰撞网格、跨子关卡配件、提示与聚焦切换、缓存失效和上屏回退。可选的游戏 EXE 参数只用于读取文件并在私有数据副本中验证接口解析与提示材质字段，不运行游戏。测试日志在 `build`。
- [网格工具](tools/build_mesh.py) 需要 Python、NumPy、OpenCV、Shapely 2 和 mapbox-earcut。运行 `python tools\build_mesh.py` 后重新编译即可。脚部校验点针对当前印刷图设置。二进制开头为两个小端 uint32（顶点数、索引数），然后为每顶点 8 个 float32（位置、法线、UV）与 int32 索引。
- 运行 `node tools\preview.cjs` 可重新生成离线预览。只用 Node.js 内置模块。
- 运行 `powershell -NoProfile -File tools\package.ps1` 重新打包并核对三个成员。上线前仍需在目标版本中实机检查。

引擎函数通过游戏代码特征和原生反射表定位。组件字段、虚表槽和部分数据结构仍与版本相关。后台线程只向 UnrealWindow 投递消息，场景对象的查找和修改都在窗口消息回调中执行。插件不修改游戏可执行代码，但会接入窗口消息处理。
