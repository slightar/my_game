# PRTS 创作 Agent

第一版在 Windows 命令行中生成角色草稿。一个任务包含两条 PRTS 台词（交战和普通清场）、一套现有动作模板的配置、两个可试放的技能。导出的角色使用随项目附带的示例小人，可用游戏现有的角色导入工具导入。`prts.json` 是台词草稿，供审阅和后续接入旁白播放。

## 运行

在已配置 CMake 的项目根目录中执行：

```powershell
cmake --build cmake-build-debug --target content_agent character_tool
.\cmake-build-debug\content_agent.exe '设计远程弩手灰隼，技能为一发伤害为 3 的重箭和三发各 1 伤害的散射，另写两条简短 PRTS 台词。'
```

程序复用可执行文件旁 `save/character_generation.json` 的 `apiHost`。模型、Prompt、输出长度和执行预算集中在 `config/content_agent.json`，构建时复制到可执行文件旁，默认使用 `qwen3.8-max`。可在目标文本后加一个聊天模型名覆盖配置。密钥优先读取 `DASHSCOPE_API_KEY`，否则读取同目录下被 Git 忽略的 `save/character_api.local.json`。普通调用会发送创作需求、工具约束和结果到百炼文本模型，可能消耗推理额度。

战斗定位缺失时，模型可以返回 `{"clarify":"需要补充的信息"}`，程序显示说明并以 `needs_information` 结束。明确要求未实现机制时，可返回 `{"unsupported":"能力边界及替代建议"}`，程序显示说明并以 `unsupported` 结束。两种分支均不保存角色。是否触发这两种分支由模型判断，程序校验反馈格式。生成配置的字段与用户自然语言是否完全一致仍需预览核对。

预览会显示角色说明、台词、动作设置、技能实际效果参数和输出目录。按 **Y** 保存，按 **N** 或 Esc 拒绝，按 **Ctrl+C** 取消。确认等待最多 45 秒。任务日志位于 `save/content-agent/`，已确认的草稿位于 `save/content-agent/drafts/<任务编号>/`。

确认后可导入角色。把命令中的 `<任务编号>` 替换为预览中显示的任务编号：

```powershell
.\cmake-build-debug\character_tool.exe import '.\cmake-build-debug\save\content-agent\drafts\<任务编号>\character.json'
```

启动游戏，在角色编队中选择导入的角色即可使用技能与动作。PRTS 台词可直接查看草稿目录中的 `prts.json`。

## 执行约定

`content_agent.cpp` 维护对话上下文，解释模型输出的 JSON，按白名单执行工具，并把调用和结果都追加到下一轮上下文。模型决定如何设计内容以及何时提交修正和结束。Harness 决定参数边界、验收规则、结束状态和确认权限。CLI 负责百炼传输、预览、输入和文件保存。

| 动作 | 输入与返回 | 权限与边界 |
| --- | --- | --- |
| `read_creation_context` | 参数必须为 `{}`，返回支持的动作、台词和技能约束 | 可自动执行，纯读取，可重复调用 |
| `validate_draft` | 参数为 `{"draft": {...}}`，检查字段并试放两个技能，返回候选编号或具体错误 | 可自动执行，仅更新任务内存中的候选，无文件写入 |
| `finish` | `{"finish":"draft_N"}`，指定当前已校验的候选 | 进入人工确认。只有明确同意后程序才写出该草稿 |

工具接受的数据结构见 [Harness 源码](../src/content_agent.cpp)。程序拒绝白名单外的工具和未知字段，不接受模型指定文件路径。成功意味着通过角色结构检查、技能试放、台词字段检查，并写出完整草稿目录。预览用于检查文案、数值和创作需求是否相符。

每次模型请求计一步，最多 8 步，单次模型等待最多 30 秒，总任务时限 150 秒。本地工具仅处理有限大小的数据，完成后检查 2 秒的执行预算。模型可修正两次工具或协议错误，传输错误直接结束。取消或超时会停止等待并丢弃迟到的模型结果，服务端可能仍在处理已经接收的请求。日志记录任务编号、时间、轮次、参数字节数、工具结果、模型状态和最终状态，省略密钥和完整请求正文。

## 验证

```powershell
cmake --build cmake-build-debug --target content_agent_tests
ctest --test-dir cmake-build-debug -R '^content_agent_tests$' --output-on-failure
```

自动测试模拟参数错误后修正、白名单拒绝、步数用尽、保存异常、人工同意与拒绝、取消和模型失败。实验报告的正常流程使用一次真实百炼运行，附对应 JSONL 日志和草稿预览。当前图像 API 与运行时 PRTS 播放是后续接入点，动作部分使用已有模板与幅度配置。

## 实验七评测

固定集位于 `tests/experiment7/cases.json`，包含六个正常输入、两个信息不足输入及两个超出能力输入。每个版本使用相同文件，评测脚本逐项核对状态、角色名、模板、技能数值及台词必要字段。正常样例自动向隔离草稿确认入口输入 Y，用于测试保存，不发布正式游戏角色。

```powershell
.\tools\evaluate_content_agent.ps1 -Executable .\cmake-build-debug\content_agent.exe -OutputDirectory .\output\experiment7\revised
```

脚本将每例终端输出、JSONL、角色与台词产物及结构化汇总保存在指定输出目录。日志采集实际调用次数和可用的 Token 统计，汇总中的 `human_review` 留给文案及语义复核。重新运行会产生真实模型费用。基线通过检出 `07f816a` 在独立构建目录重新构建，修订版模型配置可与该基线的内置 Prompt 比较。
