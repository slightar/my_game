# 角色工坊可靠性评测

本评测从游戏所用的 CharacterGenerationJob::Start 发起任务，直到 Take 返回结果。角色分析、提示词组装、候选图解析、下载重试和错误处理都执行生产代码。HTTP 传输回放 cases.json 里的响应，下载成功时返回随用例保存的小尺寸 PNG。运行不需要 API 密钥。settings.example.json 是工坊配置示例，各用例在默认设置上覆盖 smart、model 或动作类型。

## 运行

在项目根目录使用 C++20 工具链、CMake 和 Python 3，先配置项目，再执行以下命令。首次配置需要 raylib，可沿用项目已有的构建目录。

```powershell
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --config Release --target workshop_eval
python tests/workshop_eval/run.py build/workshop_eval.exe output/new-run.json
python tests/workshop_eval/run.py build/workshop_eval.exe output/new-repeat.json --repeat 3 --cases W03 W05 W16 W17 W21
```

Visual Studio 等多配置生成器的程序在 build/Release 目录。Linux 或 macOS 使用相应的可执行文件路径。每次运行使用新的输出文件名。用例出现未通过时程序退出码为 1，结果仍保存；中断后还没执行的用例保留 unrun。

## 阅读结果

每个任务独立起进程，使用固定输入、空状态、无缓存。id 对应测试题目，task 标识单次执行。trace 顺序列出调用类型、相对时间和返回结果。A、G、D 依次代表分析、生图、下载。图片按返回字节与固定图片一致来判断，模型输出结构按 expect 里的名称、降级标志、错误提示及调用次序来判断。用例也检查生图参数、基础动作指令、下载链接和鉴权的传递位置。manual_review 预留给需要人工确认的外观结果。

分母为所选用例总数（含重复次数）。均值采用任务内部从发起到取出结果的本地墙钟时间，包含预期拒绝、未通过用例和下载等待；10 秒超时按 10000 ms 计。运行器启动故障没有任务内耗时，以 measured 标记实际计入数量。回放的云端请求、费用均为 0，Token 不适用。

## 版本与复现

| 版本 | Commit | 完整结果 | 稳定性结果 |
| --- | --- | --- | --- |
| 实验八工坊快照和统一评测 | 284ac40 | results/baseline.json | results/baseline-repeat.json |
| 第一轮，分析字段校验 | 2a43e44 | results/round1.json | — |
| 第二轮，扫描所有图片候选 | 26046c7 | results/round2.json | results/final-repeat.json |

用 Git 工作树检出对应 Commit，分别编译该版本的 workshop_eval 并运行同版本的 run.py。每版使用同一测试集。23 项全量回归只验已列条件，图像画风、朝向和走路连续性仍需在工坊中预览。

查看某一用例在三个版本的记录：

```powershell
python tests/workshop_eval/inspect_results.py W17 output/W17.html tests/workshop_eval/results/baseline.json tests/workshop_eval/results/round1.json tests/workshop_eval/results/round2.json
```

