# Afghanistan '11 简体中文汉化

为 Steam 版 *Afghanistan '11*（Unity 2017.4，App ID 580710）制作的非官方简体中文汉化。汉化直接写入游戏文件，不需要 BepInEx 等运行时插件。

本仓库**只包含汉化文本和工具脚本，不包含任何游戏文件**。使用前需要你自己拥有正版游戏。

## 汉化范围

| 内容 | 状态 |
| --- | --- |
| 界面文字（菜单、设置、按钮、弹窗，约 420 处） | 已汉化 |
| 任务简报、目标、教程、单位描述、勋章、军衔、报纸新闻、选举、事件日志等（约 1,700 条） | 已汉化 |
| `Assembly-CSharp.dll` 内硬编码的界面文字（194 处） | 已汉化 |
| 字体 | 为所有动态字体添加中文后备字体（微软雅黑 / 黑体 / 宋体） |
| 图片里的文字（地图地名、"OPPOSING FORCES" 等） | 无法内嵌，保留英文 |
| 程序用英文枚举名拼接的文字（Fuel / Rations / Ammo、地形、天气等） | 无法完全内嵌，会中英混排 |
| 人名、村庄名、ANA / FOB / IED 等缩写 | 有意保留英文 |
| 语音、Steam 启动器 `autorun.exe`、手册 PDF | 不在范围内 |

## 使用方法

### 环境

- Windows，Python 3.10+
- `pip install -r requirements.txt`
- .NET Framework 4.x（Windows 自带，用于编译 DLL 补丁工具）

### 步骤

1. 把本仓库放在游戏目录下，命名为 `_汉化工具`：

   ```
   Afghanistan 11\
     A11.exe
     A11_Data\
     _汉化工具\        <- 本仓库
   ```

   如果放在别处，设置环境变量 `A11_GAME_DIR` 指向游戏目录。

2. 备份原版文件到游戏目录下的 `_汉化备份_原版文件\`。脚本始终从这份备份读取原文，所以可以重复运行：

   ```bat
   cd /d "<游戏目录>"
   mkdir _汉化备份_原版文件\Managed
   copy A11_Data\*.assets _汉化备份_原版文件\
   copy A11_Data\level* _汉化备份_原版文件\
   copy A11_Data\globalgamemanagers _汉化备份_原版文件\
   del _汉化备份_原版文件\*.resS
   copy A11_Data\Managed\Assembly-CSharp*.dll _汉化备份_原版文件\Managed\
   ```

3. 编译 DLL 补丁工具（下载 dnlib 3.6.0 并用系统自带的 `csc.exe` 编译 `ilstr.cs`）：

   ```bat
   build_ilstr.bat
   ```

4. 运行 `重新应用汉化.bat`。

游戏更新或在 Steam 中“验证游戏文件完整性”后汉化会被覆盖，先重新备份（第 2 步），再运行第 4 步即可。

### 还原英文

在 Steam 中验证游戏文件完整性，或把 `_汉化备份_原版文件\` 中的文件复制回 `A11_Data\`。

## 工作原理

- **资源文件**：游戏构建不含 type tree，`common.py` 用 [UnityPy](https://github.com/K0lb3/UnityPy) + TypeTreeGeneratorAPI 从游戏的托管 DLL 生成。生成器会把 `List<string>` 字段误标为 `string`，`FixedGen` 在构建节点树前修正了这个问题。修正后所有可读对象读写往返逐字节一致。
- **白名单**：`collect.py` 中的 `WL` 只匹配显示用字段（`m_Text`、`_title`、`_description`、`_content*._value/_altValue` 等），音效名、预制体名、`_key` 等内部键一律不动，避免破坏游戏逻辑。
- **安全检查**：`apply_assets.py` 会校验译文与原文的 `{占位符}` 和 `<富文本标签>` 是否一致，不一致的条目自动跳过。
- **DLL**：`ilstr.cs`（基于 [dnlib](https://github.com/0xd4d/dnlib)）按“类型 + 方法 + IL 偏移 + 原文”精确替换 `ldstr`，只改界面相关的位置。补丁列表见 `dll_patch.tsv`。

## 文件说明

| 文件 | 说明 |
| --- | --- |
| `tr/t*.json` | 译文，键为英文原文 |
| `tr/i*.json` | 长文本译文，键为 `mb_units_sorted.json` 中的序号 |
| `tr/dll.json` | DLL 硬编码文字译文 |
| `mb_units_sorted.json` | 提取出的全部待译英文原文（按长度排序） |
| `dll_patch.tsv` | DLL 补丁位置表（Base64 编码的原文与译文） |
| `common.py` / `collect.py` / `apply_assets.py` | 资源读取、白名单、写入脚本 |
| `ilstr.cs` | DLL 字符串导出 / 补丁工具源码 |

## 声明

非官方粉丝汉化，与 Slitherine、Every Single Soldier、RetroEpic Software 无关。*Afghanistan '11* 及相关商标归其各自所有者所有。译文文件中包含用于匹配的游戏英文原文。
