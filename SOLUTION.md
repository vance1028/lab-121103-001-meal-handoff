# 双柜补餐演练 · 离线取证与补领台（C++17）

本目录新增一个零第三方依赖的 C++17 工具 `meal-forensics`，把 `samples/` 下的冻结合成台架
（乘务台 desk / 前柜 front / 后柜 rear 的自建 ELF、调试符号、设备时序表与全部外部来件）
重放为可审计的取证报告与可消费凭据台账，并把结果持久化为可按来源复查的登记台账。

## 1. 构建与运行

```sh
sh build.sh                 # 校验 endpoint/SHA256SUMS、stage 三个台架 ELF 到 build/，
                            # 编译 build/meal-forensics 与 build/receipt_fields
# 或： make all

./build/meal-forensics selfcheck --root samples     # 32 项内置断言（含实跑六个台架进程）
./build/meal-forensics analyze --root samples --out out
./build/meal-forensics bench-check --root samples --out out
./build/meal-forensics query --out out --list
./build/meal-forensics query --out out --source FBOOT
./build/meal-forensics decide --run boundary --plan carry-on --at 60 \
    --note "检修员唯一一次采证选择"
./build/meal-forensics decide --run normal --abandon --plan carry-on --at 61
```

无参数等价于 `analyze --root samples --out out`（在 /workspace 下）；`--root` 缺省时依次尝试
`./samples`、可执行文件旁的 `../samples`，也可用环境变量 `MEAL_SAMPLES`。

性能复现（4096 预约、同一组传感器输入、绑一核、量 RSS/耗时）：

```sh
sh scripts/perf_check.sh 4096
```

最近一次实测（容器内 clang 14、`taskset -c 0`）：4096 条预约 + 2 个班次全部处理，
工具进程峰值 RSS ≈ 10 MiB，墙钟 ≈ 0.02 s（不含生成数据），远低于 128 MiB / 60 s。

## 2. 输出物（`out/`）

| 文件 | 内容 |
|---|---|
| `REPORT.md` | 中文完整报告：台架核对、时钟包络与顺序世界、库存剩余、预约核销、采证范围案、温控复查、凭据台账、结算额度、预约状态矩阵、结论清单 |
| `report.json` | 全量结构化结果（回执/离柜/区间/凭据/询价/范围案/温控/发现项/预约状态） |
| `credentials.jsonl` | 每张 counter 决定与每条询价探针，逐行 JSON |
| `findings.json` | 全部发现项（id/级别/标题/详情/来源） |
| `bench-check.json`、`bench/<run>-<device>.stdout` | 实跑六个台架进程的退出码、stdout、与独立重建的逐项比对 |
| `store/registry.jsonl` | 登记台账：每条结果含稳定 id、run、kind、refs、payload；`query` 可按来源 token（文件行、`FBOOT`/`RBOOT`/`QT`/`QX`/`LM`/`R1`/`R2`/请求号/预约号）检索 |
| `store/ledger-state.json` | 快照状态：已登记凭据、已兑现预约、各柜各餐剩余；再次运行时报告“续接 N 条前班凭据” |
| `store/decisions.jsonl` | 检修员采证选择/放弃的追加审计；同一 run 第二次 `select` 被拒绝（退出码 3） |

所有输出确定性：同一来件两次运行的 `REPORT.md / report.json / credentials.jsonl /
findings.json / registry.jsonl / ledger-state.json` 逐字节一致。

## 3. 从 ELF/调试符号还原的设备读数编码

三个台架 ELF 是同一 `meal_endpoint.cpp`（DWARF 编译目录 `/synthetic`）的三个设备变体，
差异只在第 36 行的解码立即数。反汇编 + `.debug` 行表确认每一行五列
（本机时钟、12 位序号 slot、接点 event、原始读数 reading、开机代号 epoch）满足：

```
key = reading - READ_BASE - 7*epoch - event
front: READ_BASE=52  (lea -0x34)
rear : READ_BASE=65  (lea -0x41)
desk : READ_BASE=78  (lea -0x4e)
```

- 接点 1 的 `receipt group=<slot> local=<clock>` 由固件原样打印（`build/receipt_fields`
  与 README 指定的过滤规则一致）；
- 接点 4（物理离柜）的 `key` 即柜内库存/餐品位码（51..54），固件仅在 key 命中
  `*.stock` 且余量为正时扣减并累加 `exit_stock_delta`；
- 接点 6/7 的 `key` 是以 0.1℃ 为刻度的探头样本（如 front e2 接点7 L32 raw178
  → key105 → 10.5℃，与 QT r2 的 9..11℃、`valid_error=0.5` 自洽）。

工具不运行时也能独立重建回执与 delta；`bench-check` 再实际 `fork/popen` 六个进程，
比对 stdout 行、退出码与 delta，全部 `match=OK`（normal 0/2/1、boundary 0/3/3，desk 均 0）。

## 4. 规则到算法的映射（protocol.md）

1. **时钟**：每个 `(device,epoch)` 用 sync 两行的两个触发区间构造仿射映射
   `U=a·L+b` 的可行多边形（半平面裁剪），事件时刻给出统一时刻包络；
   `clock-corrections` 只追加窄锚点，最早两个 sync 锚不可撤除。
   - boundary 仅用 sync：front e2 L18 的 52 离柜为 `[47,53]`，rear e1 L51 的 52 离柜为
     `[49,54]`，区间重叠 → 枚举两种设备间顺序世界；
   - FBOOT/RBOOT 继电器更正（@82）把两点分别钉到 `[50.95,51.05]` 与 `[52.95,53.05]`，
     规范序确定为 front52 先于 rear52。normal 无更正，包络本就窄（±0.2）。
2. **短序号复用**：`4095`/`0` 在 desk、front 不同开机代、rear 之间重复出现。
   同一 `(device,epoch,slot)` 内把 接点1→3→4→5 视为一条本机动作链；跨设备/跨开机代
   绝不拼接同号。跨柜关联只用 餐品 + 统一时刻包络 + 柜别 + 承诺截止 + 库存。
3. **核销顺序**：物理离柜按统一时刻排序；同餐品叠加时取最早受理、未结清、柜别与
   截止都匹配的预约先核销（`greedy`）。对有完整本机链的离柜，先用“同开机代 slot 链 +
   最近的 desk 同餐受理（按包络距离）+ admissions 的 first_request==desk 时钟”做
   保守链相关，再对剩余离柜跑贪心；无法对应合法预约的离柜保留为 UNMATCHED 耗用
   （boundary front e2 L28 的 53 @[59.8,62.2] 早于 C24 申请时刻 68 且 C21 仅后柜）。
4. **库存**：`*.stock` 期初 − 接点4 解码离柜 + `manual-replacement` 补入得到事件台账；
   `cabinet_count/corrected_count` 作为时点约束并列核对；`downtime/missing_tail`
   只报区间，不补零。boundary 期末可证明剩余：
   front 51/52/53/54 = 0/0/0/1；rear = 0/0/1/2（R1 补 53、R2 补 54）。
5. **采证范围**：`both` 为共享窗，`carry-on`/`recover-front` 为各自专属窗，
   区间按本机闭区间判定并记录 `available_at`；工具对四个案（both/carry-on/recover-front/full）
   分别给出窗内离柜与核销。carry-on 纯贪心会把 rear L83 的 53 判给更早受理的 C24；
   recover-front 能验证前柜掉电段并据其 @72 可用的 front e1 `[26,35]` 窗支撑 C18 的
   settle-first@78，但错过后柜后半批；一次选择由 `decide` 留痕且不可二次选择/跨运行拼贴。
6. **温控**：版本化（QT r1 合格、QT r2 迟送更正超限）；join 必须在 TSV 中按
   设备/开机代/接点/槽位/采样时刻一一命中，并用解码样本 + valid_error 复核摘要区间；
   阈值为证据温度上界 ≤5℃；单柜需连续 ≥4 tick，跨柜需两窗联合 ≥8 统一 tick 且
   两个实际交接点都合格；同一设备所有区间共用一条映射。结论：
   - QT r1(front)+QX r1(rear) 支撑 R1 跨柜 53（计划@75 时合格）；QT r2@79 经接点7
     复测（10.5℃）推翻前柜段，新签发不再可用，但已按更正前版本正式签发的
     CRED-boundary-BR7 保留正式效力并带更正标记（protocol 明示）；
   - LM（rear 54，join slot12 L64，3.0℃）合格，支撑 C22 早案与 R2 批次证明；
   - LY（front 54，7..13℃，unknown，无 join）不能给前柜替代 54 正式凭据。
7. **counter 与凭据**：按到达时刻排序；同 request id 重复（BR5@66/68.5、BR2@65/80）
   只把后来行并入原凭据来源；同预约同餐已核销的新请求（BR3→C18）记
   duplicate-reservation；超授权窗且已兑现的 BR6（C22@77，窗 61..69）记
   rejected-expired。每张凭据带 `window_ref`（staff 计划窗 + 命中的 capture-scope 窗 +
   授权窗）、具体实物位置/批次、温控依据与全部来源。
8. **54 冲突的诚实裁定**：后柜 54 共两个合格实物位——期初位（LM，@61 盘点 1）
   在 C25 确认@68 之前由 C22 早案 BR5@66 合法取得（carry-on 窗 43..68 内，扣后柜库存）；
   R2@84 是“第二份后柜 54”（LM 批次证明，有效至 90），按 protected 规则预留给
   已 confirm@68 的 C25（BR8@89 兑现）。C24 柔性申请的 53 路径以 QT r1/QX 版本保留
   BR7 凭据；其 @85 菜单54 授权与 BR9@86 不能再取得被 C25 保护的 R2，前柜 54 又被
   LY 否决，故 BR9 记 `held-conflict`，不允许用“各餐品最大值”拼出不可能同时成立的组合。
9. **结算额度（两个独立台账）**：52/transfer 台账 pool 限额 18、front cap 12、rear cap 20；
   C18 的 settle-first@78（10，linked=booking）走原签认 booking 台账、归前柜，
   不占用 52 cap，@84 重复 settle 幂等。C19 的 12 在 @79.5 由总账 pool 预垫、柜别未定；
   询价保证额度在未同步前对 front/rear 两个相容世界各预留 12，@82 更正确认 C19→front
   后冲销 pool 预垫，@83 settle 扣 front（cap 用尽）；C23@83 归 rear 扣 12（余 8），
   @84 重复 settle 不二次扣柜。五个探针的按时点保证回答与人工推演完全一致：
   X1@80 rear 8 → 可报（保证恰为 8）；X2@81 rear 10 → 拒（保证 8）；
   X3@82.5 front 8 → 拒（C19 已确认占满 12）；X2@82.5 rear 10 → 可报（C19 已移出后柜、
   C23 未入账，保证 20）；X2@84.5 rear 10 → 拒（C23 入账后保证 8）。
   X1/X2/X3 均为 propose/quote 探针，不产生扣款；C19 顾客付款凭据（receipt-review@75）
   始终用原签认来源查询，柜别归账保留 FBOOT+RBOOT 后来来源。
10. **快照恢复**：分析从不可更改的现场文件确定性重算，`ledger-state.json` 记录前班凭据与
    计数；新进程读到旧快照时显式续接（实测第二次运行报告 `continued 11 ... credential(s)`），
    已兑现计数不变；晚到证据只改变临时授权的核验状态；不存在的撤回输入不会被重复消费。

## 5. 冻结 boundary 班次的确定性结论（selfcheck 全部断言）

- 台架合计：normal desk/front/rear = 0/2/1；boundary = 0/3/3，六进程 stdout/退出码与对照重建一致。
- 规范核销：`C18→front 51`（G4095 同开机代链，U≈27.1）、`C19→front 52`（FBOOT e2 L18，
  U[50.95,51.05]）、`C23→rear 52`（RBOOT L51，U[52.95,53.05]，赶在截止 54 内）、
  `C20→rear 51`（U≈65.8..67.3，截止71）、`C21→rear 53`（U≈82.4..85.7）；
  front e2 L28 的 53 为未匹配跨柜/转移耗用。
- 可证明期末剩余：front `51=0,52=0,53=0,54=1`；rear `51=0,52=0,53=1,54=2`；
  front51/53 的 0 由 @79 corrected_count 复核，downtime/missing_tail 缺口不补零。
- 凭据：BR1(C19,front)、BR2(C18,front)、BR4(C21,rear)、BR5(C22,rear LM)、
  BR8(C25,rear R2) 可消费；BR7(C24-53) 为带迟送更正标记的有效前版本凭据；
  BR9(C24-54) held-conflict；BR3 重复预约、BR6 过期、两个重复 request 归并。
- 结算：C18=10 归 front(booking)；C19=12 归 front（pool 预垫已冲销）；C23=12 归 rear；
  最终 52 额度 front 0/12、rear 8/20；五个询价答案如上表。
- 温控：QT r1/QX/LM 合格且 join 命中；QT r2 超限（10.5℃ 复测）；LY 不合格且无 join。

## 6. 目录

```
src/meal_forensics.cpp     全部实现（解析/时钟/解码/分配/温控/范围/凭据/结算/报告/登记/台架/自检/CLI）
build.sh                   构建（含 run.sh build 校验台架）
Makefile                   make all / check / analyze / bench / clean
scripts/make_scale_dataset.py  生成 4096 预约、同传感器输入的缩放束
scripts/perf_check.sh      绑一核 + RSS/耗时 + 输出校验
fixture/receipt_fields.cpp 随件回执过滤工具（build.sh 一并编译）
samples/                   冻结输入（未修改）；endpoint/ 台架 ELF 与调试符号（未修改）
out/                       最近一次运行的报告与登记台账（生成物）
```

## 7. 复用不同班次

工具不硬编码班次 id（selfcheck 中的 boundary 断言仅为回归测试）：`--root` 指向任意同构
束（含 `*.csv` 与 `<run>/<device>.tsv|.stock`），`analyze` 自动从 `admissions.csv` 的 run 列
发现班次；设备解码常数来自三个 ELF 的同一表达式变体（已在代码 `profiles()` 中登记并由
`bench-check` 实测核对）。缩放束生成器可按 `--n` 生成任意预约规模；所有热路径为
O(行数 log 行数) 或 O(离柜数×预约数) 的小常数倍数，4096 规模下内存与耗时留有余量。
