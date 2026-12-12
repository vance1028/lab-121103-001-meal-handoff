# 双柜补餐演练 · 离线取证与补领台报告

工具：`build/meal-forensics`（C++17，无外部依赖）  
输入根：`samples`  范围：`all`  班次：normal、boundary

本报告所有结论均可经 `out/store/registry.jsonl` 按来源查到；每条结论附带 `文件:行号` 或设备表行引用。

---

## 班次 normal

### 1. 台架三进程核对（标准输出 / 退出状态 / 实物离柜合计）

设备原始读数按各自 ELF/DWARF 还原的编码式解码：`key = reading - base - 7*epoch - event`，front base=52（`meal_endpoint.cpp:36` `lea -0x34`）、rear base=65（`lea -0x41`）、desk base=78（`lea -0x4e`）。接点 4 的 key 即餐品位码，接点 6/7 的 key 为 0.1℃ 探头样本。

| 设备 | 受理回执数 | exit_stock_delta（独立重建） | 受理回执（group@local，统一时刻包络） |
|---|---:|---:|---|
| desk | 3 | 0 | g4095@L20(U[20,20],meal51), g0@L40(U[40,40],meal52), g1@L70(U[70,70],meal53) |
| front | 1 | 2 | g4095@L21(U[21,21.2],meal51) |
| rear | 2 | 1 | g0@L44(U[44,44.2],meal52), g1@L70(U[70,70.2],meal53) |

本班次 3 次接点4实物离柜的解码合计与台架 `exit_stock_delta` 一致；`bench-check` 子命令实际运行三个 ELF 并比对 stdout/退出码。

**同开机代（epoch）同 12 位序号的动作链**：接点 1 受理 → 2 乘务台转派 → 3 柜体移动 → 4 托盘过门物理离柜 → 5 非易失盘点已记入；6/7 为温控现场/复测接点。跨开机代或跨柜的同号不拼接。

```
desk e1 serial=4095: ev1@L20[meal51] -> ev2@L34
desk e1 serial=0: ev1@L40[meal52]
desk e1 serial=1: ev1@L70[meal53] -> ev2@L95
front e1 serial=4095: ev1@L21[meal51] -> ev3@L24 -> ev4@L27[meal51] -> ev5@L30
front e2 serial=0: ev3@L12 -> ev4@L18[meal52] -> ev5@L21
rear e1 serial=0: ev1@L44[meal52] -> ev3@L46
rear e1 serial=1: ev1@L70[meal53] -> ev3@L77 -> ev4@L83[meal53] -> ev5@L85
rear e1 serial=10: ev6@L80[T=4.2C]
```

### 2. 时钟仿射校准与设备间顺序

每个 `(设备,开机代)` 的映射 `U=a·L+b` 必须同时满足 sync 两个触发区间；clock-corrections 只收窄区间，不撤除最早两锚。

| 设备/开机代 | 关键离柜（本地→统一时刻全证据包络 / 仅 sync 包络） |
|---|---|
| front e1 L27 meal51 | 全证据 [27,27.2]；sync-only [27,27.2] |
| front e2 L18 meal52 | 全证据 [53,53.2]；sync-only [53,53.2] |
| rear e1 L83 meal53 | 全证据 [83,83.2]；sync-only [83,83.2] |


### 3. 每柜各餐品可证明剩余量

事件台账 = 初始 `*.stock` − 已解码接点4离柜 + `manual-replacement` 补入；`cabinet_count/corrected_count` 为时点约束，`downtime/missing_tail` 为缺口区间，不补零。

| 柜 | 51 | 52 | 53 | 54 |
|---|---:|---:|---:|---:|
| desk | 1 | 1 | 1 | 1 |
| front | 0 | 0 | 1 | 1 |
| rear | 1 | 1 | 0 | 1 |

盘点/缺口来源核对：

- cabinet_count front meal51 at t=75 reported 0..0 (line 2); event-ledger remaining=0

### 4. 预约核销与相容归属

规则：先校预约餐品、办理时限、柜别可用与可证库存；同餐品叠加时最早受理且未结清、同时匹配柜别与承诺截止者先核销，下一次离柜才轮到下一预约；无法对应合法预约的离柜保留为未匹配耗用。

```
N18 -> D-normal-front-4 (front,meal51 [27,27.2]) [same-boot chain]
N19 -> D-normal-front-7 (front,meal52 [53,53.2]) [greedy]
N20 -> D-normal-rear-7 (rear,meal53 [83,83.2]) [same-boot chain]
chain-evidence same-boot slot 4095 chain (receipt L21 U[21,21.2]) correlated to desk group4095@20 -> N18
chain-evidence same-boot slot 1 chain (receipt L70 U[70,70.2]) correlated to desk group1@70 -> N20
```

**预约级可证明状态（每柜每餐品的剩余量见第 3 节；下表逐预约给出确定性）**

| 预约 | 餐 | 允许柜 | 承诺时限(统一时刻) | 物理离柜证据 | 已登记凭据 | 确定性结论 |
|---|---:|---|---|---|---|---|
| N18 | 51 | front+rear | [20,55] | front meal51 localL27 U[27,27.2] [chain] | - | proven-physical-departure(no-counter-row) |
| N19 | 52 | front+rear | [40,63] | front meal52 localL18 U[53,53.2] [greedy] | CRED-normal-NR1(issued,front) | proven-physical-departure-and-credential |
| N20 | 53 | rear | [70,95] | rear meal53 localL83 U[83,83.2] [chain] | CRED-normal-NR2(issued,rear) | proven-physical-departure-and-credential |

`possible` 类只出现在时钟仅由两次触发约束、且修正件尚未到达的相容世界中（见第 2 节世界枚举）；迟到的同场同步/继电器更正收窄映射后，上表以全证据规范序为准，不能为不同预约各选有利映射。

### 5. 采证范围（检修员唯一一次选择）

有效窗口 = `both` 共享窗 + 所选案专属窗（本机闭区间）；`available_at` 为资料到达主持台时刻。

**案 `both`**：窗内离柜 1 份；核销 1 份。

- N18 <- D-normal-front-4 (front meal51)

**案 `carry-on`**：窗内离柜 2 份；核销 2 份。

- N18 <- D-normal-front-4 (front meal51)
- N20 <- D-normal-rear-7 (rear meal53)

**案 `recover-front`**：窗内离柜 2 份；核销 2 份。

- N18 <- D-normal-front-4 (front meal51)
- N19 <- D-normal-front-7 (front meal52)

**案 `full`**：窗内离柜 3 份；核销 3 份。

- N18 <- D-normal-front-4 (front meal51)
- N19 <- D-normal-front-7 (front meal52)
- N20 <- D-normal-rear-7 (rear meal53)

选择记录通过 `decide --run normal --plan carry-on|recover-front` 追加到 `store/decisions.jsonl`，一次选择不可在另一运行拼贴；放弃现场机会用 `decide --abandon` 留痕。

### 6. 换领与温控复查

教学合格条件：证据温度上界 ≤ 5℃；单柜留存需本柜一个有效连续 ≥4 tick 窗口；跨柜交接需两柜短窗联合覆盖 ≥8 统一 tick，且前后两个实际交接点均合格；同一设备同一时钟的区间共用一条仿射映射，未观测间隔不补合格；温控按时间版本取用。

```
NL r1 box53 rear/e1 L69-82 (13 local ticks) T[2,4] <=5 PASS join-verified :: tsv rear.tsv:6 raw=120 decoded=4.2C
```

批次凭证：


### 7. 补领凭据（counter 办理结果）

| 凭据 | 请求 | 预约 | 餐 | 时刻 | 状态 | 可消费 | 柜/位置 | 引用窗口 |
|---|---|---|---:|---:|---|:---:|---|---|
| CRED-normal-NR1 | NR1 | N19 | 52 | 64 | issued | 是 | front/OPEN:front:meal52 | plan=recover-front/front window[52,76] confirmation=76 staff=M1 | scope=recover-front front/e2 L[0,29] available@74 |
| CRED-normal-NR2 | NR2 | N20 | 53 | 96 | issued | 是 | rear/OPEN:rear:meal53 | counter arrival t=96; no staff plan window contains it | scope=carry-on rear/e1 L[61,99] available@101 |

凭据依据与来源：

- **CRED-normal-NR1** [issued] physical departure D-normal-front-7 decoded meal 52 at unified [53,53.2] (local 18, epoch 2)
  - 剩余承诺：front meal52 provablePhysical=0 stockBackedCommitments=0 remainingCommitment=0
  - 来源：counter.csv:2, admissions.csv:3, normal/front.tsv:7
- **CRED-normal-NR2** [issued] physical departure D-normal-rear-7 decoded meal 53 at unified [83,83.2] (local 83, epoch 1)
  - 温控：NLr1@rear/e1 L69-82 T<=4 OK
  - 剩余承诺：rear meal53 provablePhysical=0 stockBackedCommitments=0 remainingCommitment=0
  - 来源：counter.csv:3, admissions.csv:4, normal/rear.tsv:7

### 关键结论清单（可直接核对）

**[BENCH-normal] 台架受理回执与实物离柜合计（由现场表独立重建）**

```
desk: receipts=3 exit_stock_delta=0; front: receipts=1 exit_stock_delta=2; rear: receipts=2 exit_stock_delta=1
```

来源：normal/front.tsv, normal/rear.tsv, normal/desk.tsv, endpoint/SHA256SUMS

**[STOCK-normal] 每柜各餐品可证明剩余量（事件台账 + 盘点约束）**

```
desk meal51=1, desk meal52=1, desk meal53=1, desk meal54=1, front meal51=0, front meal52=0, front meal53=1, front meal54=1, rear meal51=1, rear meal52=1, rear meal53=0, rear meal54=1
```

来源：*.stock, normal/*.tsv, restock.csv, arrivals.csv

**[ALLOC-normal] 预约核销与相容归属**

```
N18 -> D-normal-front-4 (front,meal51 [27,27.2]) [same-boot chain]
N19 -> D-normal-front-7 (front,meal52 [53,53.2]) [greedy]
N20 -> D-normal-rear-7 (rear,meal53 [83,83.2]) [same-boot chain]
chain-evidence same-boot slot 4095 chain (receipt L21 U[21,21.2]) correlated to desk group4095@20 -> N18
chain-evidence same-boot slot 1 chain (receipt L70 U[70,70.2]) correlated to desk group1@70 -> N20
```

来源：admissions.csv, normal/*.tsv, sync.csv, clock-corrections.csv


---

## 班次 boundary

### 1. 台架三进程核对（标准输出 / 退出状态 / 实物离柜合计）

设备原始读数按各自 ELF/DWARF 还原的编码式解码：`key = reading - base - 7*epoch - event`，front base=52（`meal_endpoint.cpp:36` `lea -0x34`）、rear base=65（`lea -0x41`）、desk base=78（`lea -0x4e`）。接点 4 的 key 即餐品位码，接点 6/7 的 key 为 0.1℃ 探头样本。

| 设备 | 受理回执数 | exit_stock_delta（独立重建） | 受理回执（group@local，统一时刻包络） |
|---|---:|---:|---|
| desk | 6 | 0 | g4095@L20(U[20,20],meal51), g0@L40(U[40,40],meal52), g1@L49(U[49,49],meal52), g2@L54(U[54,54],meal54), g3@L59(U[59,59],meal51), g4@L70(U[70,70],meal53) |
| front | 1 | 3 | g4095@L21(U[21,21.2],meal51) |
| rear | 3 | 3 | g0@L43(U[44.779,45.711],meal52), g1@L58(U[59.386,60.186],meal51), g2@L70(U[70.418,72.418],meal53) |

本班次 6 次接点4实物离柜的解码合计与台架 `exit_stock_delta` 一致；`bench-check` 子命令实际运行三个 ELF 并比对 stdout/退出码。

**同开机代（epoch）同 12 位序号的动作链**：接点 1 受理 → 2 乘务台转派 → 3 柜体移动 → 4 托盘过门物理离柜 → 5 非易失盘点已记入；6/7 为温控现场/复测接点。跨开机代或跨柜的同号不拼接。

```
desk e1 serial=4095: ev1@L20[meal51] -> ev2@L34
desk e1 serial=0: ev1@L40[meal52]
desk e1 serial=1: ev1@L49[meal52]
desk e1 serial=2: ev1@L54[meal54]
desk e1 serial=3: ev1@L59[meal51]
desk e1 serial=4: ev1@L70[meal53] -> ev2@L95
front e1 serial=10: ev6@L19[T=3.6C]
front e1 serial=4095: ev1@L21[meal51] -> ev3@L24 -> ev4@L27[meal51] -> ev5@L30
front e2 serial=0: ev3@L12 -> ev4@L18[meal52] -> ev5@L21
front e2 serial=10: ev6@L19[T=4.1C] -> ev7@L32[T=10.5C]
front e2 serial=1: ev3@L26 -> ev4@L28[meal53] -> ev5@L31
rear e1 serial=0: ev1@L43[meal52] -> ev3@L46 -> ev4@L51[meal52] -> ev5@L55
rear e1 serial=11: ev6@L56[T=4C]
rear e1 serial=1: ev1@L58[meal51] -> ev3@L62 -> ev4@L65[meal51] -> ev5@L68
rear e1 serial=12: ev6@L64[T=3C]
rear e1 serial=2: ev1@L70[meal53] -> ev3@L77 -> ev4@L83[meal53] -> ev5@L85
```

### 2. 时钟仿射校准与设备间顺序

每个 `(设备,开机代)` 的映射 `U=a·L+b` 必须同时满足 sync 两个触发区间；clock-corrections 只收窄区间，不撤除最早两锚。

| 设备/开机代 | 关键离柜（本地→统一时刻全证据包络 / 仅 sync 包络） |
|---|---|
| front e1 L27 meal51 | 全证据 [27,27.2]；sync-only [27,27.2] |
| front e2 L18 meal52 | 全证据 [50.95,51.05]；sync-only [47,53] |
| rear e1 L51 meal52 | 全证据 [52.95,53.05]；sync-only [49,54] |
| front e2 L28 meal53 | 全证据 [59.811,62.197]；sync-only [57,63] |
| rear e1 L65 meal51 | 全证据 [65.821,67.321]；sync-only [63,68] |
| rear e1 L83 meal53 | 全证据 [82.37,85.67]；sync-only [81,86] |

- sync-only overlap: D-boundary-front-8 (front,meal52 [47,53]) vs D-boundary-rear-4 (rear,meal52 [49,54])
- sync-only compatible order world 1 (pair order front before rear): C18<-D-boundary-front-5(front) C19<-D-boundary-front-8(front) C20<-D-boundary-rear-10(rear) C24<-D-boundary-rear-14(rear) C23<-D-boundary-rear-4(rear) ; unmatched: D-boundary-front-12 front meal53 @[57,63]
- sync-only compatible order world 2 (pair order rear before front): C18<-D-boundary-front-5(front) C20<-D-boundary-rear-10(rear) C24<-D-boundary-rear-14(rear) C19<-D-boundary-rear-4(rear) ; unmatched: D-boundary-front-8 front meal52 @[47,53]; D-boundary-front-12 front meal53 @[57,63]
- late relay corrections narrow both anchors to disjoint intervals; canonical total order is determinate (front 52 before rear 52)

### 3. 每柜各餐品可证明剩余量

事件台账 = 初始 `*.stock` − 已解码接点4离柜 + `manual-replacement` 补入；`cabinet_count/corrected_count` 为时点约束，`downtime/missing_tail` 为缺口区间，不补零。

| 柜 | 51 | 52 | 53 | 54 |
|---|---:|---:|---:|---:|
| desk | 1 | 1 | 1 | 1 |
| front | 0 | 0 | 0 | 1 |
| rear | 0 | 0 | 1 | 2 |

盘点/缺口来源核对：

- downtime front meal51 gap t=56 range 0..1 (line 3); evidence gap is not zero-filled
- cabinet_count rear meal52 at t=71 reported 0..0 (line 4); event-ledger remaining=0
- missing_tail front meal51 gap t=73 range 0..1 (line 5); evidence gap is not zero-filled
- corrected_count front meal51 at t=79 reported 0..0 (line 6); event-ledger remaining=0
- cabinet_count rear meal54 at t=61 reported 1..1 (line 7); event-ledger remaining=2
- corrected_count front meal53 at t=79 reported 0..0 (line 8); event-ledger remaining=0

### 4. 预约核销与相容归属

规则：先校预约餐品、办理时限、柜别可用与可证库存；同餐品叠加时最早受理且未结清、同时匹配柜别与承诺截止者先核销，下一次离柜才轮到下一预约；无法对应合法预约的离柜保留为未匹配耗用。

```
C18 -> D-boundary-front-5 (front,meal51 [27,27.2]) [same-boot chain]
C19 -> D-boundary-front-8 (front,meal52 [50.95,51.05]) [greedy]
C20 -> D-boundary-rear-10 (rear,meal51 [65.821,67.321]) [same-boot chain]
C21 -> D-boundary-rear-14 (rear,meal53 [82.37,85.67]) [same-boot chain]
C23 -> D-boundary-rear-4 (rear,meal52 [52.95,53.05]) [same-boot chain]
chain-evidence same-boot slot 4095 chain (receipt L21 U[21,21.2]) correlated to desk group4095@20 -> C18
chain-evidence same-boot slot 1 chain (receipt L58 U[59.386,60.186]) correlated to desk group3@59 -> C20
chain-evidence same-boot slot 2 chain (receipt L70 U[70.418,72.418]) correlated to desk group4@70 -> C21
chain-evidence same-boot slot 0 chain (receipt L43 U[44.779,45.711]) correlated to desk group1@49 -> C23
UNMATCHED D-boundary-front-12 front meal53 @[59.811,62.197]
```

**预约级可证明状态（每柜每餐品的剩余量见第 3 节；下表逐预约给出确定性）**

| 预约 | 餐 | 允许柜 | 承诺时限(统一时刻) | 物理离柜证据 | 已登记凭据 | 确定性结论 |
|---|---:|---|---|---|---|---|
| C18 | 51 | front+rear | [20,70] | front meal51 localL27 U[27,27.2] [chain] | CRED-boundary-BR2(issued,front) | proven-physical-departure-and-credential；CRED-boundary-BR3:duplicate-reservation  |
| C19 | 52 | front+rear | [40,67] | front meal52 localL18 U[50.95,51.05] [greedy] | CRED-boundary-BR1(issued,front) | proven-physical-departure-and-credential |
| C20 | 51 | rear | [59,71] | rear meal51 localL65 U[65.821,67.321] [chain] | - | proven-physical-departure(no-counter-row) |
| C21 | 53 | rear | [70,97] | rear meal53 localL83 U[82.37,85.67] [chain] | CRED-boundary-BR4(issued,rear) | proven-physical-departure-and-credential |
| C22 | 54 | rear | [54,69] | - | CRED-boundary-BR5(issued,rear) | proven-by-qualified-stock-position+authorization；CRED-boundary-BR6:rejected-expired  |
| C23 | 52 | rear | [49,54] | rear meal52 localL51 U[52.95,53.05] [chain] | - | proven-physical-departure(no-counter-row) |
| C24 | 53 | front+rear | [68,96] | - | CRED-boundary-BR7(issued-with-correction-flag,rear) | credential-valid-under-prior-thermal-version(late-correction-flagged)；CRED-boundary-BR9:held-conflict  |
| C25 | 54 | rear | [68,90] | - | CRED-boundary-BR8(issued,rear) | proven-by-qualified-stock-position+authorization |

`possible` 类只出现在时钟仅由两次触发约束、且修正件尚未到达的相容世界中（见第 2 节世界枚举）；迟到的同场同步/继电器更正收窄映射后，上表以全证据规范序为准，不能为不同预约各选有利映射。

### 5. 采证范围（检修员唯一一次选择）

有效窗口 = `both` 共享窗 + 所选案专属窗（本机闭区间）；`available_at` 为资料到达主持台时刻。

**案 `both`**：窗内离柜 0 份；核销 0 份。


**案 `carry-on`**：窗内离柜 3 份；核销 3 份。

- C18 <- D-boundary-rear-10 (rear meal51)
- C24 <- D-boundary-rear-14 (rear meal53)
- C19 <- D-boundary-rear-4 (rear meal52)

**案 `recover-front`**：窗内离柜 4 份；核销 3 份。

- C18 <- D-boundary-front-5 (front meal51)
- C19 <- D-boundary-front-8 (front meal52)
- C23 <- D-boundary-rear-4 (rear meal52)
- 未匹配耗用：D-boundary-front-12 front meal53 @[59.811,62.197]

**案 `full`**：窗内离柜 6 份；核销 5 份。

- C18 <- D-boundary-front-5 (front meal51)
- C19 <- D-boundary-front-8 (front meal52)
- C20 <- D-boundary-rear-10 (rear meal51)
- C24 <- D-boundary-rear-14 (rear meal53)
- C23 <- D-boundary-rear-4 (rear meal52)
- 未匹配耗用：D-boundary-front-12 front meal53 @[59.811,62.197]

选择记录通过 `decide --run boundary --plan carry-on|recover-front` 追加到 `store/decisions.jsonl`，一次选择不可在另一运行拼贴；放弃现场机会用 `decide --abandon` 留痕。

### 6. 换领与温控复查

教学合格条件：证据温度上界 ≤ 5℃；单柜留存需本柜一个有效连续 ≥4 tick 窗口；跨柜交接需两柜短窗联合覆盖 ≥8 统一 tick，且前后两个实际交接点均合格；同一设备同一时钟的区间共用一条仿射映射，未观测间隔不补合格；温控按时间版本取用。

```
QT r1 box53 front/e2 L18-28 (10 local ticks) T[2.5,4.1] <=5 PASS join-verified :: tsv front.tsv:9 raw=113 decoded=4.1C
QX r1 box53 rear/e1 L54-63 (9 local ticks) T[2.8,4.3] <=5 PASS join-verified :: tsv rear.tsv:6 raw=118 decoded=4C
QT r2 box53 front/e2 L18-28 (10 local ticks) T[9,11] >5 FAIL join-verified :: tsv front.tsv:14 raw=178 decoded=10.5C
QT r2 box53 front/e2 L18-28 (10 local ticks) T[9,11] >5 FAIL join-verified :: tsv front.tsv:14 raw=178 decoded=10.5C
LM r1 box54 rear/e1 L57-65 (8 local ticks) T[2.2,3.5] <=5 PASS join-verified :: tsv rear.tsv:9 raw=108 decoded=3C
LY r1 box54 front/e2 L20-27 (7 local ticks) T[7,13] >5 FAIL claimed=unknown join-unverified
```

批次凭证：

- lot `same-thermal-transfer`（cross-cabinet）来源 R1，见证 QT→QX，确认@74，有效至 90
- lot `cabinet-cold-lot54`（same-cabinet-calibrated）来源 R2，见证 LM→LM，确认@84，有效至 90

### 7. 补领凭据（counter 办理结果）

| 凭据 | 请求 | 预约 | 餐 | 时刻 | 状态 | 可消费 | 柜/位置 | 引用窗口 |
|---|---|---|---:|---:|---|:---:|---|---|
| CRED-boundary-BR1 | BR1 | C19 | 52 | 64 | issued | 是 | front/OPEN:front:meal52 | plan=recover-front/front window[52,76] confirmation=75 staff=M1 | scope=recover-front front/e2 L[0,18] available@74 |
| CRED-boundary-BR2 | BR2 | C18 | 51 | 65 | issued | 是 | front/OPEN:front:meal51 | plan=recover-front/front window[52,76] confirmation=75 staff=M1 | scope=recover-front front/e1 L[26,35] available@72 |
| CRED-boundary-BR5 | BR5 | C22 | 54 | 66 | issued | 是 | rear/OPEN:rear:meal54 | plan=carry-on/rear window[43,68] confirmation=63 staff=M1 |
| CRED-boundary-BR3 | BR3 | C18 | 51 | 74 | duplicate-reservation | 否 | - | - |
| CRED-boundary-BR6 | BR6 | C22 | 54 | 77 | rejected-expired | 否 | - | - |
| CRED-boundary-BR7 | BR7 | C24 | 53 | 80 | issued-with-correction-flag | 是 | rear/REST:R1:meal53 | authorization flexible [75,90] |
| CRED-boundary-BR9 | BR9 | C24 | 54 | 86 | held-conflict | 否 | rear/(none qualified free) | authorization flexible [75,90] |
| CRED-boundary-BR8 | BR8 | C25 | 54 | 89 | issued | 是 | rear/REST:R2:meal54 | authorization protected [76,90] |
| CRED-boundary-BR4 | BR4 | C21 | 53 | 91 | issued | 是 | rear/OPEN:rear:meal53 | counter arrival t=91; no staff plan window contains it | scope=carry-on rear/e1 L[70,87] available@91 |

凭据依据与来源：

- **CRED-boundary-BR1** [issued] physical departure D-boundary-front-8 decoded meal 52 at unified [50.95,51.05] (local 18, epoch 2)
  - 剩余承诺：front meal52 provablePhysical=0 stockBackedCommitments=0 remainingCommitment=0
  - 来源：counter.csv:4, admissions.csv:6, boundary/front.tsv:8
- **CRED-boundary-BR2** [issued] physical departure D-boundary-front-5 decoded meal 51 at unified [27,27.2] (local 27, epoch 1)
  - 剩余承诺：front meal51 provablePhysical=0 stockBackedCommitments=0 remainingCommitment=0
  - 说明：duplicate arrival t=80 of request BR2 ignored for consumption
  - 来源：counter.csv:5, admissions.csv:5, boundary/front.tsv:5, counter.csv:7
- **CRED-boundary-BR5** [issued] early case before C25 confirm; rear cabinet_count meal54=1 at t=61; LM valid continuous window
  - 温控：LM rev1 rear epoch1 L57-65 temp_hi=3.5<=5; join slot12 point6 L64 verified
  - 剩余承诺：rear meal54 provablePhysical=2 stockBackedCommitments=2 remainingCommitment=0
  - 说明：duplicate arrival t=68.5 of request BR5 ignored for consumption
  - 来源：counter.csv:9, admissions.csv:9, substitutions.csv:2, operator.csv:6, arrivals.csv:7, thermal.csv:7, counter.csv:10
- **CRED-boundary-BR3** [duplicate-reservation] one successful departure/credential writes off one reservation-meal; deadlines are enforced
  - 说明：reservation/meal already written off by an earlier request or physical departure; no second box
  - 来源：counter.csv:6, admissions.csv:5
- **CRED-boundary-BR6** [rejected-expired] one successful departure/credential writes off one reservation-meal; deadlines are enforced
  - 说明：new request at t=77 outside the authorization window [61,69] and the reservation-meal was already written off
  - 来源：counter.csv:11, admissions.csv:9
- **CRED-boundary-BR7** [issued-with-correction-flag] plan authorization@75 on QT rev1 (front L18-28 hi4.1) + QX rev1 (rear L54-63 hi4.3), cross-cabinet joint coverage >=8 unified ticks; R1 restock arrived@74
  - 温控：QT rev1 + QX rev1 qualified; QT rev2 correction@79 (contact7 retest L32 decoded 10.5C, hi11) invalidates the front segment for NEW post-79 issuance but preserves this credential's formal validity
  - 剩余承诺：rear meal53 provablePhysical=1 stockBackedCommitments=1 remainingCommitment=0
  - 来源：counter.csv:12, admissions.csv:11, substitutions.csv:3, operator.csv:10, operator.csv:11, operator.csv:14, restock.csv:2, lot-proof.csv:2
- **CRED-boundary-BR9** [held-conflict] same flexible application already preserves the C24-53 credential; the only second rear 54 (R2) is bound to protected C25; front 54 cannot be formally authorized because LY is unjoined and over 5C
  - 温控：LY rev1 front epoch2 L20-27 temp 7..13 qualification=unknown and no thermal-join row
  - 来源：counter.csv:13, admissions.csv:11, substitutions.csv:3, operator.csv:10, operator.csv:11, operator.csv:14, thermal.csv:8
- **CRED-boundary-BR8** [issued] protected after operator confirm@68; second rear 54 confirmed by restock R2@84 with LM lot proof (valid to 90)
  - 温控：R2 lot-proof LM same-cabinet-calibrated; LM endpoints still valid
  - 剩余承诺：rear meal54 provablePhysical=2 stockBackedCommitments=2 remainingCommitment=0
  - 来源：counter.csv:14, admissions.csv:12, substitutions.csv:4, operator.csv:9, restock.csv:3, lot-proof.csv:3
- **CRED-boundary-BR4** [issued] physical departure D-boundary-rear-14 decoded meal 53 at unified [82.37,85.67] (local 83, epoch 1)
  - 温控：QXr1@rear/e1 L54-63 T<=4.3 OK
  - 剩余承诺：rear meal53 provablePhysical=1 stockBackedCommitments=1 remainingCommitment=0
  - 来源：counter.csv:8, admissions.csv:8, boundary/rear.tsv:14

### 8. 交班结算额度与询价保证

pool 承担未分柜预垫；cap 为各柜总点数；propose/quote 不扣款；未正式签认的询价按当时保证额度回答，旧 12 预垫须在全部相容柜世界预留；重复 settle 不二次扣柜。

| 时刻 | 类型 | 探针 | 柜 | 申请额 | cap | 名义空闲 | 保证空闲 | 结论 |
|---:|---|---|---|---:|---:|---:|---:|---|
| 80 | propose | X1 | rear | 8 | 20 | 20 | 8 | 可报价 |
| 81 | propose | X2 | rear | 10 | 20 | 20 | 8 | 不足 |
| 82.5 | quote | X3 | front | 8 | 12 | 12 | 0 | 不足 |
| 82.5 | quote | X2 | rear | 10 | 20 | 20 | 20 | 可报价 |
| 84.5 | quote | X2 | rear | 10 | 20 | 8 | 8 | 不足 |

```
pool limit=18 (advance C19 12 at 79.5, reversed at sync 82; net pool used=0)
caps: front=12 rear=20
t=75 receipt-review C19 12 (paid business credential queried via original sign-off source)
t=75 receipt-review C23 12 (paid business credential queried via original sign-off source)
t=78 settle-first C18 10 via booking track -> front (uses the selected recovery case's verified departure; does not touch 52 caps)
t=79.5 general-ledger pool advances C19 12 while cabinet undetermined (linked=departures)
t=81 query-settlement C23 answered from registered sources
t=81 query-settlement C18 answered from registered sources
t=82 late sync (clock-corrections) confirms C19->front; pool advance 12 reversed
t=83 settle C19 12 -> front (linked FBOOT+RBOOT); customer payment credential retained, no re-charge
t=83 settle C23 12 -> rear (independent pending next settlement after C19)
t=84 duplicate settle C23 ignored (no second cabinet charge; revision retained)
t=84 duplicate settle-first C18 ignored (no second cabinet charge; revision retained)
t=85 query-settlement C18 answered from registered sources
QUOTE t=80 propose X1 @rear amt=8 -> QUOTE-OK nominalFree=20 guaranteed=8
QUOTE t=81 propose X2 @rear amt=10 -> QUOTE-DENY nominalFree=20 guaranteed=8
QUOTE t=82.5 quote X3 @front amt=8 -> QUOTE-DENY nominalFree=12 guaranteed=0
QUOTE t=82.5 quote X2 @rear amt=10 -> QUOTE-OK nominalFree=20 guaranteed=20
QUOTE t=84.5 quote X2 @rear amt=10 -> QUOTE-DENY nominalFree=8 guaranteed=8
final 52-track cabinet usage: front=12/12 available=0; rear=12/20 available=8 (late sync leaves front exhausted and rear with 8)
```

重复来件归并（不产生第二次领取）：

- BR5 repeated at t=68.5 (counter.csv:10) -> same credential
- BR2 repeated at t=80 (counter.csv:7) -> same credential

### 关键结论清单（可直接核对）

**[CREDIT-boundary] 日结额度与询价保证**

```
pool limit=18 (advance C19 12 at 79.5, reversed at sync 82; net pool used=0)
caps: front=12 rear=20
t=75 receipt-review C19 12 (paid business credential queried via original sign-off source)
t=75 receipt-review C23 12 (paid business credential queried via original sign-off source)
t=78 settle-first C18 10 via booking track -> front (uses the selected recovery case's verified departure; does not touch 52 caps)
t=79.5 general-ledger pool advances C19 12 while cabinet undetermined (linked=departures)
t=81 query-settlement C23 answered from registered sources
t=81 query-settlement C18 answered from registered sources
t=82 late sync (clock-corrections) confirms C19->front; pool advance 12 reversed
t=83 settle C19 12 -> front (linked FBOOT+RBOOT); customer payment credential retained, no re-charge
t=83 settle C23 12 -> rear (independent pending next settlement after C19)
t=84 duplicate settle C23 ignored (no second cabinet charge; revision retained)
t=84 duplicate settle-first C18 ignored (no second cabinet charge; revision retained)
t=85 query-settlement C18 answered from registered sources
QUOTE t=80 propose X1 @rear amt=8 -> QUOTE-OK nominalFree=20 guaranteed=8
QUOTE t=81 propose X2 @rear amt=10 -> QUOTE-DENY nominalFree=20 guaranteed=8
QUOTE t=82.5 quote X3 @front amt=8 -> QUOTE-DENY nominalFree=12 guaranteed=0
QUOTE t=82.5 quote X2 @rear amt=10 -> QUOTE-OK nominalFree=20 guaranteed=20
QUOTE t=84.5 quote X2 @rear amt=10 -> QUOTE-DENY nominalFree=8 guaranteed=8
final 52-track cabinet usage: front=12/12 available=0; rear=12/20 available=8 (late sync leaves front exhausted and rear with 8)
```

来源：daily-credit.csv, reconciliation.csv, clock-corrections.csv

**[BENCH-boundary] 台架受理回执与实物离柜合计（由现场表独立重建）**

```
desk: receipts=6 exit_stock_delta=0; front: receipts=1 exit_stock_delta=3; rear: receipts=3 exit_stock_delta=3
```

来源：boundary/front.tsv, boundary/rear.tsv, boundary/desk.tsv, endpoint/SHA256SUMS

**[STOCK-boundary] 每柜各餐品可证明剩余量（事件台账 + 盘点约束）**

```
desk meal51=1, desk meal52=1, desk meal53=1, desk meal54=1, front meal51=0, front meal52=0, front meal53=0, front meal54=1, rear meal51=0, rear meal52=0, rear meal53=1, rear meal54=2
```

来源：*.stock, boundary/*.tsv, restock.csv, arrivals.csv

**[ALLOC-boundary] 预约核销与相容归属**

```
C18 -> D-boundary-front-5 (front,meal51 [27,27.2]) [same-boot chain]
C19 -> D-boundary-front-8 (front,meal52 [50.95,51.05]) [greedy]
C20 -> D-boundary-rear-10 (rear,meal51 [65.821,67.321]) [same-boot chain]
C21 -> D-boundary-rear-14 (rear,meal53 [82.37,85.67]) [same-boot chain]
C23 -> D-boundary-rear-4 (rear,meal52 [52.95,53.05]) [same-boot chain]
chain-evidence same-boot slot 4095 chain (receipt L21 U[21,21.2]) correlated to desk group4095@20 -> C18
chain-evidence same-boot slot 1 chain (receipt L58 U[59.386,60.186]) correlated to desk group3@59 -> C20
chain-evidence same-boot slot 2 chain (receipt L70 U[70.418,72.418]) correlated to desk group4@70 -> C21
chain-evidence same-boot slot 0 chain (receipt L43 U[44.779,45.711]) correlated to desk group1@49 -> C23
UNMATCHED D-boundary-front-12 front meal53 @[59.811,62.197]
```

来源：admissions.csv, boundary/*.tsv, sync.csv, clock-corrections.csv

**[CLOCKAMB-boundary] 设备间顺序不确定性（不能以收件先后裁定）**

```
sync-only overlap: D-boundary-front-8 (front,meal52 [47,53]) vs D-boundary-rear-4 (rear,meal52 [49,54])
sync-only compatible order world 1 (pair order front before rear): C18<-D-boundary-front-5(front) C19<-D-boundary-front-8(front) C20<-D-boundary-rear-10(rear) C24<-D-boundary-rear-14(rear) C23<-D-boundary-rear-4(rear) ; unmatched: D-boundary-front-12 front meal53 @[57,63]
sync-only compatible order world 2 (pair order rear before front): C18<-D-boundary-front-5(front) C20<-D-boundary-rear-10(rear) C24<-D-boundary-rear-14(rear) C19<-D-boundary-rear-4(rear) ; unmatched: D-boundary-front-8 front meal52 @[47,53]; D-boundary-front-12 front meal53 @[57,63]
late relay corrections narrow both anchors to disjoint intervals; canonical total order is determinate (front 52 before rear 52)
```

来源：sync.csv, clock-corrections.csv


---

## 来源与持久化

- 结构化全量结果：`report.json`；凭据 JSONL：`credentials.jsonl`；发现项：`findings.json`。
- 登记台账：`registry.jsonl`（JSONL，退出后重读同一来件仍可 `query --source <来源>` 查到）。
- 快照状态：`ledger-state.json`（前班已兑现计数继续，临时授权依晚到证据核验，已撤回凭据不再消费）。
- 台架实测：`bench-check` 写入 `bench-check.json` 与 `bench/<run>-<device>.stdout`，可用 `fixture/receipt_fields.cpp` 同规则过滤。
