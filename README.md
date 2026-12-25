# arknights-go

基于 C++20 与 raylib 5.5 的 Windows 横版动作游戏，包含主线关卡、Boss 战、PRTS 动态旁白、AI 角色工坊与 PRTS 创作 Agent。

- 仓库地址：<https://github.com/slightar/my_game>
- 最终提交分支：`master`（合并实验七 PRTS 创作 Agent 与实验八至十的角色工坊可靠性与安全修复）
- 作者：24 软工一班 24111302068 高翔

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `src/` | 游戏主程序、战斗与 Boss、世界地图、角色工坊、百炼接入、PRTS 旁白、创作 Agent |
| `tests/` | 单元测试与冒烟测试；`tests/workshop_eval/`、`tests/security_eval/` 为回放式评测 |
| `docs/` | 设计与实现说明（含架构图、AI 接入、旁白、Boss 战等） |
| `config/` | 创作 Agent 的模型、Prompt、步数与时限配置 |
| `tools/` | 资源提取、烘焙与评测脚本 |
| `examples/` | 角色 JSON 与分件示例 |
| `assets/` | 场景、角色、敌人、音频与界面资源 |
| `third_party/` | 单头文件依赖 |

## 环境与构建

- Windows 10/11 x64，CMake ≥ 3.20，C++20 编译器（MinGW-w64 g++ 或 MSVC），Ninja 或 Visual Studio 生成器。
- raylib 5.5 由 CMake `FetchContent` 拉取，首次配置需要访问 GitHub；也可用 `-DFETCHCONTENT_SOURCE_DIR_RAYLIB=<本地 raylib 源码目录>` 复用已有源码。
- 链接 Windows 系统库 `winhttp`、`comdlg32`、`imm32`，无需额外安装 HTTP 库。

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --target my_game character_tool content_agent
.\build\my_game.exe
```

`my_game.exe` 运行需要同目录下的 `assets/`（构建后自动复制）；AI 配置与角色数据位于可执行文件旁的 `save/`、`characters/`。

## AI 配置

- 密钥：优先读取环境变量 `DASHSCOPE_API_KEY`，否则读取 `save/character_api.local.json`（已被 `.gitignore` 忽略，不入库）。
- 分析模型：`qwen3.8-max`（百炼 compatible-mode）；图像模型：`qwen-image-2.0` / `qwen-image-edit` 系列。
- API Host 仅允许百炼官方域名：`https://dashscope.aliyuncs.com`、`https://dashscope-intl.aliyuncs.com` 或业务空间专属域名。
- 详细说明见 `docs/图片创建角色与百炼接入.md` 与 `docs/PRTS创作Agent.md`。

## 测试与评测

```powershell
ctest --test-dir build --output-on-failure
python tests\workshop_eval\run.py build\workshop_eval.exe output\workshop.json
python tests\security_eval\run.py build\security_eval.exe output\security.json
```

- `workshop_eval`：W01–W23 共 23 项角色工坊用例，回放 HTTP 响应，不产生云端调用与费用。
- `security_eval`：SE01–SE12 共 12 项安全用例；`security_scene` 生成 9 张界面截图与 11 项界面/落盘检查。
- `content_agent_tests`：创作 Agent 工具白名单、参数校验、步数与确认流程测试。

## 说明

- 角色工坊当前生成单张 Q 版小人图，动作由本地动作模板驱动，不等同于逐帧动画。
- 仓库内 `tests/security_eval/cases.json` 中的 `sk-fixture-secret-1234567890` 为测试用假密钥，不是真实凭据。
