# nbCode —— HP Prime G1 的 C 代码编辑器

> ⚠️ **AI 生成 / 辅助创作：DeepSeek V4.1 Flash（已人工审查）**

nbCode 是 HP Prime G1 上的原生 C 代码编辑器（nbapp 应用）。单屏 40 列（中文 20 列）
× 13 行，Unifont 字模编进镜像，不依赖外部资源。

![nbCode 编辑器](images/nbcode.png)

## 功能

- 语法高亮：C / Lua / Python / PPL / 纯文本，按文件名或 `language` 设置选择；
- 起始页工作区 / 文件浏览器（新建、删除、刷新、文件夹、触摸）；
- 编辑器：撤销/重做、自动缩进、括号配对、代码折叠、补全、查找替换；
- 全局剪贴板（最近 10 条）、字符表、符号面板、十六进制视图、帮助浮层；
- 键盘输入（Alpha / Shift 层）+ 触摸面板；帮助页（`HELP`）列出完整键位。

## 安装与运行

```bash
make -f Makefile.nbapp            # -> build/nbcode.hpappdir/
```

把 `build/nbcode.hpappdir/` 整个目录拷到 `C:\DATA\`，计算器上 **Apps → nbcode → 回车**
（由目录里的 `main.py` 装载 `nbcode.nbe`）。也可以：

```bash
nb pkg deploy nb-package-index nbcode     # 走包管理器（自动装依赖）
```

发布：把 `build/nbcode.hpappdir/` 打包成 `nbcode-<version>.zip` 上传到 Release，
并同步 `nb-package-index/packages/apps/nbcode/<version>/` 的 `payload_url` 与 `hashes.txt`。

## 基本操作

- 起始页：方向键移动，`ENTER` 打开工作区/文件，`ON` / `Esc` 退出或返回；
- 编辑：方向键移动、`ENTER` 换行、`BKSP` 删字符、`Alpha` 输入、`Shift`+键取符号；
- `MENU` 打开当前界面菜单（保存、另存、撤销、复制/剪切、剪贴板、文件信息、跳转）；
- `HELP` 显示键位表（`Esc` / `ON` / `HELP` 关闭）；
- 触摸行号可折叠/展开，触摸菜单与面板可操作。

## 设置

`nbcode.hpappdir/setting.json`：

```json
{ "theme": 0, "tab_width": 4, "show_line_numbers": true, "highlight": true,
  "readonly": false, "language": "auto", "workspaces": [], "default_workspace": 0,
  "font": "" }
```

`theme` 0 浅色 / 1 深色；`tab_width` 2–8；`language` 为 `auto`/`c`/`lua`/`py`/`ppl`/`txt`；
`workspaces` 是额外工作区列表（路径或 `["标签", "路径"]`）；`readonly` 只读。
设置写错不致命：启动器记录问题并使用默认值。`nbcode.cfg`、`nbcode.log` 是运行期文件，
可删。

## 构建与测试

需要 `make`、`python3`、`arm-none-eabi-gcc`；重新生成字模才需要 Unifont
（`/usr/share/unifont/unifont.hex` 或 `UNIFONT_HEX=`）。

```bash
make -f Makefile.nbapp           # 应用（当前构建）
make test-strings                # 用户可见字符串里不许出现 F1..F6
make test-host                   # 主机侧测试（编辑器核心，PC 上跑）
make test-emu                    # 真映像在 ARM 解释器里装载/驱动
make font                        # 重新生成字模
```

## 目录

| 路径 | 内容 |
|---|---|
| `Makefile.nbapp` | 当前应用构建（nbapp SDK 模板） |
| `Makefile` | 主机/模拟器测试、字模生成、发布打包 |
| `src/` | 可移植编辑器核心（缓冲区、编解码、高亮、渲染、UI、剪贴板、查找、折叠、键映射） |
| `port/` | 设备适配（nbapp 端口、文件、配置、终端、输入法、字体、ELF 运行） |
| `host/` | 主机测试用的端口实现 |
| `tests/` | 主机侧测试与 ARM 模拟器测试 |
| `samples/`、`include/`、`setting.json` | 首次运行样例、随应用的头文件、默认设置 |
| `tools/` | 字模生成、重定位修正、发布打包 |
| `build/` | 构建产物（生成物） |

## 许可

自有代码 MIT（见 `LICENSE`）；Unifont 字模按 OFL-1.1（包清单 `license = MIT, OFL-1.1`）。
