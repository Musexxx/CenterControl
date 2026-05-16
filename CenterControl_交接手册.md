# CenterControl 程序交接手册

> 基于当前仓库代码整理，供后续维护与二次开发交接使用。  
> 说明：归档目录**不使用** `QFileSystemWatcher`；WebSocket 为**服务端**（拷贝机连入），非客户端。

---

## 一、程序定位与运行形态

本章说明 **程序在产线上的角色、如何启动与退出、运行时产生哪些文件**。配置项含义与模块任务见 **第二章**；业务规则细则见 **第四章**；流程图见 **第五章**。

### 1.1 系统角色

CenterControl 是部署在产线中控机上的 **Qt 6 桌面程序**，用于集中管理 SSD 拷贝工单的 **log 归档、计数、MES 上报与进度展示**。它不替代拷贝机软件，而是 **旁路监控 + 汇总上报**：拷贝机仍负责写 log；中控负责 **登记工单、对盘计数、按策略上传 MES、在界面展示进度**。

典型部署形态：

- 本机运行中控 UI，通过 **UNC 网络路径** 访问拷贝机写入的归档目录（`Path/ArchiveFolder`，见 §2.2）。
- 多台拷贝机作为 **WebSocket 客户端** 连入本机 **WebSocket 服务端**（端口见 §2.6），推送新工单号。
- 根目录下待传 `.log` 由 **自动上传** 按配置批量 POST 到 MES（见 §2.4、§4.5）；操作员可随时 **手动上传**（行为与自动不同，见 §4.5）。

**重要架构约定（与常见误解相反）**：

| 项目 | 实际行为 | 详见 |
|------|----------|------|
| 归档目录监听 | **不用** `QFileSystemWatcher`（整盘），而用 `ArchivePoller` **定时快照轮询** | §2.3、§4.4 |
| WebSocket | 本程序为 **服务端**，拷贝机为客户端 | §2.6 |
| 工单总数来源 | 优先 `WorkordersRoot/<工单号>/NUM.txt`；否则旧 INI | §2.2 |
| 每日计划单 | 可选 txt 表自动导入 + 清理时表内保护 | §2.5 |

### 1.2 技术栈与构建

- **技术栈**：Qt 6（Widgets、Network、WebSockets）、C++17、CMake；MinGW / MSVC 均可构建。
- **工程入口**：`main.cpp` 仅创建 `QApplication` 与 `MainWindow`；业务均在 `MainWindow` 及其子模块中（文件划分见 §3.1）。
- **运行依赖**：与可执行文件 **同目录** 下必须有 `config.ini`；程序 **不会** 弹窗选择配置路径。`loadConfig` 失败（文件不存在、归档路径不可达、新旧 NUM 配置均未配齐等）时构造阶段抛异常，弹窗后退出（见 §2.1）。
- **网络依赖**：运行期需能访问 `ArchiveFolder`（及可选 `WorkordersRoot`、MES HTTPS）；WebSocket 端口需对本机拷贝机可达。

### 1.3 工作目录与运行时文件

| 路径/文件 | 说明 | 详见 |
|-----------|------|------|
| `config.ini` | 主配置 | 第二章各节 |
| `logs/control_YYYY-MM-DD.log` | 按日日志；单文件约 10MB 轮转，最多 5 个备份 | §3.1 `logger.*` |
| `workorders.json` | 会话快照；正常恢复流程结束后 **会删除** | §4.10、§1.5 |
| `archivePath/<工单号>/` | 每单 log 与状态文件 | §4.2 |

程序以 **当前工作目录** 解析上述相对路径（`QDir::currentPath()`）。现场部署时应用快捷方式或启动脚本 **`cd` 到安装目录** 再运行 exe，避免找不到 `config.ini` 或写到错误位置。

### 1.4 启动顺序（与 `MainWindow` 构造函数一致）

下列顺序决定「配置未生效前不会发生什么」；交接排障时可对照 `logs/` 中时间戳与 §5.1 流程图。

| 步骤 | 动作 | 失败后果 / 备注 |
|------|------|-----------------|
| 1 | 解析 `--noload` / `--autoload` | 冲突时以 `--noload` 为准，见 §1.5 |
| 2 | `initLogger` | 创建 `logs/` |
| 3 | `loadConfig` | 失败则 **整程序退出**，见 §2.1 |
| 4 | `WorkOrderCoordinator::configure` + 连接信号 | 轮询尚未 start |
| 5 | `setupUI` → WebSocket → AutoUpload → Dock | 端口见 §2.6；上传参数见 §2.4 |
| 6 | `setupSyncTimer` + 可选 `setupWorkOrderTableMonitor` | 60s 对盘见 §2.7；表路径见 §2.5 |
| 7 | `loadPreviousWorkOrders` | 受命令行与是否存在 JSON 影响，见 §4.10 |
| 8 | `WorkOrderCoordinator::start` | 仅跟踪 **未暂停计数** 工单，见 §4.3 |

完整构造/析构与 **§5.0 总图 ①～②** 对应。

### 1.5 命令行参数

实现位置：`mainwindow.cpp` 构造函数内 `QCoreApplication::arguments()`。

| 参数 | 条件与行为 | 详见 |
|------|------------|------|
| （无） | 若存在 `workorders.json`：弹窗询问 → 可选 `WorkOrderSelectionDialog` 勾选；确认后每单 **间隔 500ms** 加载 | §4.10 |
| `--autoload` | 跳过询问，JSON 内 **全部** 工单号恢复 | §4.10 |
| `--noload` | **不读** JSON，**不删除** 文件 | §4.10 |
| 二者同时 | 强制 `--noload`，日志 warning | §2.7 硬编码项 |

### 1.6 正常退出与关闭窗口

| 时机 | 行为 | 详见 |
|------|------|------|
| 用户关窗 `closeEvent` | 停轮询、停上传任务（带防重入标志） | `mainwindow_config.cpp` |
| 析构 `~MainWindow` | `saveWorkOrders` → 停协调器/WebSocket → `stopAllTasks` → 释放 `workOrders` | §5.0 ⑩ |
| 周期写入快照 | `syncAllWorkOrderCounts` 末尾、`handleAutoUploadAlert` 定时遍历末尾 | §4.6、§2.4 |
| 无工单时 | `saveWorkOrders` 会 **删除** `workorders.json` | §4.10 |

### 1.7 现场角色与数据流（简图）

便于交接人向非开发人员说明「谁写、谁读」：

```
拷贝机 ──写 .log──→ ArchiveFolder/<工单>/
拷贝机 ──WS 报单号──→ 中控登记工单、读 NUM
计划员 ──维护 txt 表──→ WorkOrderSync 自动导入（可选）
中控 ──轮询/对盘──→ 刷新界面计数
中控 ──自动/手动 POST──→ MES
中控 ──自动成功──→ .log 移入 completed/（手动上传不移动，见 §4.5）
```

更细的模块协作与信号链见 **§3.2**、**§5.0**。

---

## 二、`config.ini` 与代码对应关系

本章按 **配置节** 说明。每一节结构为：**先说明该配置对应的程序模块要做什么（主要任务与协作关系）**，**再列配置项、默认值与条件规则**；节末 **「延伸阅读」** 指向 **第四章（业务规则）**、**第五章（流程图）** 及相关章节。仓库根目录 `config.ini` 为现场样例；另有 `config_auto_cleanup_example.ini`、`config_complete_example.ini` 可作模板。

### 2.1 配置加载总则

- **唯一入口**：`MainWindow::loadConfig()`（`mainwindow_config.cpp`），构造时调用一次。
- **WebSocket 端口**：`setupWebSocketServer()` 内 **再次** `QSettings("config.ini")` 读取 `WebSocket/Port`（与 `loadConfig` 分离，改端口后需确认两处逻辑一致）。
- **路径校验**：`ArchiveFolder` 必填且 `validateNetworkPath` 必须通过；`WorkordersRoot` 非空时同样校验，失败则 **启动失败**。
- **未在代码中读取的键**（写在 ini 里 **不生效**，勿误以为已接入）：

| 键 | 说明 |
|----|------|
| `Path/DuplicateFolder` | 样例/历史配置，**当前版本无读取** |
| `[Passwords]` 整节 | **未接入** 鉴权 |
| `[Settings]/Language`、`Theme` | **未接入** UI 切换 |

**延伸阅读**：启动与加载顺序见 **§1.4**；业务规则与排障见 **§4.11**；启动流程图见 **§5.1**；`loadConfig` 改代码见 **§3.3**。

### 2.2 `[Path]` 路径配置

**对应模块与主要任务**

路径配置是整个程序的「数据根」：决定 **log 文件落在哪**、**工单期望总数从哪读**。中控不直接向拷贝机要路径，而是统一使用 `ArchiveFolder` 作为每工单的归档根；拷贝机或脚本把 `.log` 写到 `ArchiveFolder/<工单号>/` 下，本程序在此之上做轮询、计数与上传。

`WorkordersRoot` / `WorkorderConfig` 解决另一类问题：**这张工单一共要做多少片（NUM）**。没有这个总数，无法计算剩余额度、无法判断是否溢出、自动上传也无法限制「最多传多少」。因此凡自动建单入口（WebSocket、每日表）在 NUM 读不到时会直接放弃；手动添加则允许操作员补录。

实现集中在 `mainwindow_config.cpp`（`loadConfig`、`getWorkorderTotalCount`、`validateNetworkPath`）与 `mainwindow_config_ops.cpp`（写回 NUM 或旧 INI）。

**配置项与规则**

| 键 | 默认值 | 代码变量 | 运行规则 |
|----|--------|----------|----------|
| `ArchiveFolder` | 无（必填） | `archivePath` | 所有工单子目录 `archivePath/<工单号>/`；自动上传、归档轮询、手动上传、upload_status.json 均基于此路径；启动时须 `validateNetworkPath` 通过 |
| `WorkordersRoot` | 空 | `workordersRootPath` | **非空（新方式）**：总数来自 `WorkordersRoot/<工单>/NUM.txt`（文件内一行整数）；不创建 `workorderSettings`；路径非空时同样做网络可达校验 |
| `WorkorderConfig` | 无 | `workorderConfigPath` + `workorderSettings` | **仅当 `WorkordersRoot` 为空（旧方式）** 时必填；从外部 INI 的 `WorkOrders/<工单号>` 读总数；读写带 `workorder.lock` 文件锁 |
| `DuplicateFolder` | — | — | **当前版本未读取**，写在 ini 中不影响程序行为 |

**总数读取失败时**（`getWorkorderTotalCount` 返回 `-1`）：

| 入口 | 行为 |
|------|------|
| WebSocket / 每日表 | **静默跳过**，不建单（日志 warning） |
| 手动添加 | 弹窗询问是否手输总数；确认后可 `updateWorkorderConfig` 写入（新方式写 NUM.txt，旧方式写 INI） |

**延伸阅读**：目录布局与计数见 **§4.2**；四条建单路径见 **§4.1**；工单接入流程图见 **§5.2**；`getWorkorderTotalCount` 见 **§7.1**。

---

### 2.3 `[ArchivePoll]` 归档目录轮询

**对应模块与主要任务**

归档轮询由 `ArchivePoller` + `WorkOrderCoordinator` 实现（`archivepoller.cpp`、`workordercoordinator.cpp`），替代在 UNC 共享盘上不可靠的 `QFileSystemWatcher`。

其主要任务是：**在拷贝机持续写入 `.log` 时，让中控及时感知「哪个工单的磁盘文件数量变了」**，从而刷新界面上的已完成数、登记新 SSD 到 `upload_status.json`，并在开启自动上传时触发「是否够一批」的检查。它 **不会** 扫描整个 `ArchiveFolder` 下所有文件夹，只跟踪 **已在内存中登记、且操作员未点「暂停计数」** 的工单目录。

每个被跟踪工单下，轮询会比较三处 `.log` 数量：**根目录（待传）**、**overlog/**、**completed/**（名称由自动上传配置决定）。数量相对上一周期有变化时，通过信号 `workOrderDirectoryChanged` 进入 `MainWindow::onWorkOrderDirectoryChanged`（详见 §4.4）。轮询与「每 60 秒全量对盘」互补：前者快、后者纠偏。

**配置项与规则**

| 键 | 默认 | 代码变量 | 运行规则 |
|----|------|------|----------|
| `IntervalMs` | `3000` | `archivePollIntervalMs` | 传入 `WorkOrderCoordinator::configure`；`ArchivePoller` 实际间隔为 **`max(200, IntervalMs)`** 毫秒 |

**与配置的间接关系**：轮询本身不读 `[AutoUpload]`，但若 `EnableAutoUpload=true`，目录变化槽内会调用 `checkAndUploadOrder`，此时才用到 `BatchSize` 等参数。已 **暂停计数** 的工单不会进入 `syncTrackedOrders`，即 **不再被轮询**。

**延伸阅读**：暂停计数与跟踪范围见 **§4.3**；轮询→阈值上传规则见 **§4.4**；流程图见 **§5.3**；`ArchivePoller` / `onWorkOrderDirectoryChanged` 见 **§7.3**。

---

### 2.4 `[AutoUpload]` 自动上传与内存清理

**对应模块与主要任务**

`[AutoUpload]` 一节同时驱动两块能力，代码上主要由 `AutoUploadManager`（`autouploadmanager.cpp`）与 `MainWindow` 中的清理逻辑（`mainwindow_sync.cpp`、`mainwindow_upload_state.cpp`）协作完成。

**（1）自动上传（MES）**

拷贝机把组件 log 写到工单根目录后，中控需要按生产节奏批量上报 MES，并把已成功上报的文件挪到「已完成」子目录，避免重复上传。自动上传模块负责：

- 从 `archivePath/<工单>/` 读取待传 `.log`，组装固定格式的 JSON，`POST` 到 MES（URL 写死在源码，见下）；
- 按 **工单 NUM 剩余额度** 限制每批数量，必要时按文件修改时间优先传最旧的；
- 维护每单 **状态机**（空闲 / 阈值处理中 / 定时处理中 / 上传中 / 已完成），避免并发乱序；
- 失败时按 `MaxRetryCount`、`RetryDelay` 重试；成功后将文件 **移动** 到 `CompletedFolderName` 目录（默认 `completed/`）。

触发方式有两条，可并存：

| 路径 | 何时跑 | 典型场景 |
|------|--------|----------|
| **阈值上传** | 归档轮询发现变化后，主目录待传 `.log` **个数 ≥ BatchSize** | 拷贝机连续写入，攒够一批再传 |
| **定时遍历上传** | 每隔 `TimerInterval` 扫一遍内存中活跃工单，把根目录剩余待传尽量传完 | 尾数不足一批、或长时间无新变化时的扫尾 |

二者都受 `EnableAutoUpload` 总开关约束；定时遍历还会 **跳过** 已暂停计数、已在管理器内标记为 Completed 的工单。

**（2）自动清理（仅内存）**

程序把所有活跃工单保存在内存 `workOrders` 中。工单很多时，表格与轮询负担变大。自动清理 **不删磁盘上的归档目录**，只在满足策略时 **从内存移除** 已「做完」的工单，并加入 `deletedWorkOrders`，防止 WebSocket 再次自动加回。清理多在 **一次定时遍历上传结束后** 检查；进入前会刷新每日表缓存，以便正确应用「表内工单优先保留」。

**配置项与规则（自动上传）**

| 键 | 默认 | 变量/去向 | 运行规则 |
|----|------|-----------|----------|
| `EnableAutoUpload` | `true` | `autoUploadEnabled` + 管理器 | `false`：归档变化不再调阈值上传；管理器内部也不再处理上传任务 |
| `BatchSize` | `20` | `AutoUploadManager::batchSize` | 阈值路径：主目录待传数 **≥ BatchSize** 才触发；单批最多 `min(BatchSize, NUM−已上传)` |
| `MaxRetryCount` | `3` | 管理器 | 单批 HTTP/业务失败后的重试上限 |
| `RetryDelay` | `5000` | 管理器 | 重试前等待（毫秒） |
| `UploadTimeout` | `60000` | 管理器 | 单次 POST 超时（毫秒） |
| `CompletedFolderName` | `completed` | 管理器 | 自动上传成功后，`.log` 移入 `archivePath/<工单>/<该名>/`；界面「已上传」计数也以此目录为准 |
| `BatchInterval` | `2000` | 管理器 | 同一工单连续两批之间的间隔（毫秒） |
| `TimerInterval` | `600000` | 管理器内 `timerUpload` | 定时遍历周期（毫秒）；到期后 `handleAutoUploadAlert` 遍历各单 |

**MES 接口（非 config）**：`https://www.msik.com.cn/MES.WebApi/api/CommonDataExchangeIOW/ExcangePostData`，定义于 `autouploadmanager.cpp` 与 `mainwindow_manual_upload.cpp`。手动上传走同一 URL，但 **不移动文件**，且 JSON 中 Remarks/UserNo 与自动上传不同（见 §4.5）。

**配置项与规则（自动清理）**

| 键 | 默认 | 变量 | 运行规则 |
|----|------|------|----------|
| `EnableAutoCleanup` | `0` | `autoCleanupMode` | 见下表；读入时 `true`→`1`，`false`→`0`，负值归 `0` |
| `AutoCleanupThreshold` | 代码默认 `1000`（现场 ini 常写 `40`） | `autoCleanupThreshold` | 仅当 **当前内存工单数 > 该值** 才执行 `performAutoCleanup` |

**`EnableAutoCleanup` 模式语义**（还须满足：已完成=已上传、不在每日表保护名单内等，见 §4.8）：

| 模式值 | 模块行为概要 | 单工单可删条件（补充） |
|--------|----------------|------------------------|
| `0` | 关闭自动清理 | — |
| `1` | 严格：只有「做满且传满」才移出内存 | `uploadedCount == totalCount` |
| `>1`（如 `2`、`5`） | 放宽：允许距总数差 `mode` 片以内 | `completedCount > totalCount − mode` |

清理执行前 **强制** `reloadWorkOrderTableIfChanged(false)`，保证 `DailyTablePriority` 用的是最新表文件内容（与 `[WorkOrderSync]` 联动）。

**延伸阅读**：自动/手动 MES 差异见 **§4.5**；自动清理判定见 **§4.8**；60s 对盘与快照写入见 **§4.6、§4.10**；流程图见 **§5.4、§5.5**；`AutoUploadManager` 见 **§7.4**。

---

### 2.5 `[WorkOrderSync]` 每日 / 紧急工单表

**对应模块与主要任务**

工单表同步解决的是：**计划生产工单往往事先列在一份 txt 里（每日计划、紧急插单表），希望中控自动把这些单号加入监控，而不必等拷贝机 WebSocket 上报或人工逐条添加。**

实现位于 `mainwindow_ui_docks.cpp`：`setupWorkOrderTableMonitor` 在 `setupSyncTimer` 时挂载；核心函数 `reloadWorkOrderTableIfChanged`、`parseWorkOrderTableFile`。

模块做三件事：

1. **监视表文件**：对 `TableFilePath` 使用 `QFileSystemWatcher`（文件被记事本/脚本原子替换时会重新注册路径）；
2. **定时轮询**：按 `PollIntervalMs` 再读一遍，避免仅依赖 watcher 漏事件；
3. **增量导入**：解析出工单号集合后，对 **尚未在内存、不在忽略名单、不在 pending 初始化中** 的单号，调用与 WebSocket 相同的 `onNewWorkOrderReceived("TABLE", 工单号)`，后续走建目录、读 NUM、扫盘同一套流程。

同一模块还维护内存集合 `m_dailyTableOrders`，供 **自动清理** 使用：当 `DailyTablePriority=1` 时，表内的单即使磁盘上已满，也 **不会被自动清理移出内存**，避免计划单过早从界面消失。

若 `TableFilePath` **为空**，上述逻辑 **整段不启动**（无 watcher、无轮询、不自动导入）；`DailyTablePriority` 仍会被读取，但无表文件时保护名单为空。

**配置项与规则**

| 键 | 默认 | 代码变量 | 运行规则 |
|----|------|------|----------|
| `TableFilePath` | 空 | `workOrderTableFilePath` | 非空：启用表同步；空：**功能关闭** |
| `PollIntervalMs` | `10000` | `m_workOrderTablePollTimer` | 生效值 **`max(1000, 配置值)`** 毫秒 |
| `DailyTablePriority` | `1` | `dailyTablePriority` | 配置非 `0` 一律当作 `1`：表内工单 **跳过自动清理**；`0`：清理时不因「在表中」而豁免 |

**表文件格式**：每行一个工单号；空行忽略；以 `#` 或 `;` 开头的行视为注释。文件修改时间或大小变化才重新解析；解析失败则 **保留上一版缓存** 并打日志。

**与其它配置的配合**：新单仍须 `WorkordersRoot`/`WorkorderConfig` 能读到 NUM，否则该工单号 **不会** 被导入（与 WebSocket 规则一致）。

**延伸阅读**：建单路径（含表导入）见 **§4.1**；清理时表内保护见 **§4.8**；流程图见 **§5.2**；`reloadWorkOrderTableIfChanged` 见 **§7.4**。

---

### 2.6 `[WebSocket]` 拷贝机接入

**对应模块与主要任务**

WebSocket 模块（`websocketserver.cpp`、`mainwindow_websocket.cpp`）让中控作为 **服务端** 监听端口，多台拷贝机作为客户端连入。主要任务包括：

- 接受连接并在右侧 Dock 显示已注册的 **machineId**；
- 解析客户端发来的 JSON，提取 **新工单号**，交给 `onNewWorkOrderReceived` 走统一建单流程（读 NUM、建 `archivePath` 子目录、写 `upload_status.json`、延迟扫盘）；
- 连接断开时更新连接列表。

这是现场 **实时插单** 的主通道：拷贝机开始拷某工单时即可推送单号，无需人工在界面添加。规则上与每日表、手动添加共享同一套 **忽略名单、pending 防重、NUM 校验**（见 §4.1）。

端口在 `setupWebSocketServer()` 中 **单独** 读 `config.ini`（与 `loadConfig` 不是同一次读取），改端口后需确认已保存 ini 并重启程序。

**配置项与规则**

| 键 | 默认 | 运行规则 |
|----|------|----------|
| `Port` | `8080` | `WebSocketServer::start(port)`；绑定失败记 error，**不阻止** 其它模块初始化 |

**协议要点**（实现见 `websocketserver.cpp`）：客户端先发含 `machineId` 的注册报文；上报工单时 JSON 内带 `orders` 数组，每项含 `orderNumber`，每收到一个有效单号发射 `newWorkOrderReceived(machineId, orderNumber)`。

**延伸阅读**：建单与忽略名单见 **§4.1、§4.7**；连接 Dock 见 **§4.9**；流程图见 **§5.2**；`onNewWorkOrderReceived` 见 **§7.2**。

### 2.7 硬编码、非 config 的周期参数

| 行为 | 间隔 | 位置 |
|------|------|------|
| 全量对盘 `syncAllWorkOrderCounts` | **60 秒** 固定 | `mainwindow_ui_docks.cpp` `setupSyncTimer` |
| 恢复工单加载间隔 | 每单 **500ms** 错开 | `loadPreviousWorkOrders` |
| 新工单扫盘延迟 | **100ms** | `initializeNewWorkOrder` |

交接时若需改 60 秒同步周期，必须 **改代码** 或后续加配置项；改 `TimerInterval` 只影响 MES 定时遍历上传（见 **§2.4**）。

**延伸阅读**：对盘与 `workorders.json` 见 **§4.6、§4.10**；启动恢复间隔见 **§1.5**；启动流程见 **§5.1**；`setupSyncTimer` 见 **§3.1**。

### 2.8 配置与功能对照速查

| 现场需求 | 应改配置 |
|----------|----------|
| 归档变化更灵敏 | 减小 `ArchivePoll/IntervalMs`（不低于 200ms） |
| 攒够一批再传 | 调整 `AutoUpload/BatchSize`、`EnableAutoUpload` |
| 定期扫尾上传 | `AutoUpload/TimerInterval` |
| 内存工单过多 | `EnableAutoCleanup`、`AutoCleanupThreshold`、必要时 `DailyTablePriority` |
| 自动导入计划单 | 配置 `WorkOrderSync/TableFilePath` + `PollIntervalMs` |
| 拷贝机连不上 | `WebSocket/Port`、防火墙、本机 IP |
| 总数读不到 | 检查 `WorkordersRoot` 与 `NUM.txt`，或旧 INI `WorkOrders` 段 |

**延伸阅读**：上表各能力对应的 **模块任务** 见 **§2.2～§2.6**；**条件规则** 见 **第四章** 各节；**流程图** 见 **§5.0～§5.5**；现象仍无法解释时见 **§4.11**。

---

## 三、源码模块与主文件

本章面向 **接手改代码** 的开发者：说明源码如何按职责拆分、改某功能应打开哪些文件、模块间谁调用谁。配置与业务规则分别见 **第二章**、**第四章**；端到端流程见 **第五章**。

### 3.1 模块总览

| 模块 | 主要文件 | 职责与交接要点 | 业务/配置交叉引用 |
|------|----------|----------------|-------------------|
| 入口 | `main.cpp` | `QApplication`、`MainWindow` | §1.4 |
| 主窗口生命周期 | `mainwindow.cpp`、`mainwindow.h` | 构造顺序、成员与信号声明、析构停服 | §1.4、§1.6 |
| 配置与持久化 | `mainwindow_config.cpp` | `loadConfig`、`validateNetworkPath`、`getWorkorderTotalCount`、`loadPreviousWorkOrders`、`saveWorkOrders`、`processExistingFiles`、`closeEvent` | §2.1～§2.2、§4.10 |
| 配置写入 | `mainwindow_config_ops.cpp` | `updateWorkorderConfig`、NUM.txt / 旧 INI 写入、`workorder.lock` | §2.2 |
| UI 表格 | `mainwindow_ui_table.cpp` | `setupUI`、`updateTable`、`updateRow`、行着色、行内按钮、`syncTrackedOrders` | §4.9 |
| Dock / 定时器 | `mainwindow_ui_docks.cpp` | 消息 Dock、连接 Dock、**60s** `syncTimer`、`setupWorkOrderTableMonitor`、`reloadWorkOrderTableIfChanged` | §2.5、§2.7、§4.6 |
| WebSocket | `websocketserver.*`、`mainwindow_websocket.cpp` | 监听、解析 JSON、`onNewWorkOrderReceived`、`initializeNewWorkOrder`、`processWorkOrderFiles` | §2.6、§4.1 |
| 归档轮询 | `archivepoller.*`、`workordercoordinator.*` | 快照、`orderFolderChanged` → `workOrderDirectoryChanged` | §2.3、§4.4 |
| 用户操作 | `mainwindow_actions.cpp` | `onAddWorkOrder`、`onDeleteWorkOrder`、`onUpdateTotal`、`onWorkOrderDirectoryChanged`、暂停计数、删 log | §4.1、§4.3、§4.7、§4.9 |
| 手动上传 | `mainwindow_manual_upload.cpp` | `onUpload`、`uploadLogFiles`、MES POST | §4.5 |
| 自动上传 | `autouploadmanager.*` | 阈值/定时、队列、重试、`moveFilesToCompleted` | §2.4、§4.4～§4.5 |
| 上传状态 | `mainwindow_upload_state.cpp` | `upload_status.json` 读写、`setupAutoUploadManager`、`handleAutoUploadAlert`、自动上传成功/失败槽 | §4.2、§2.4 |
| 同步与清理 | `mainwindow_sync.cpp` | `syncAllWorkOrderCounts`、`countAllLogFilesInOrderFolder`、`performAutoCleanup`、`cleanupCompletedWorkOrders` | §4.6、§4.8 |
| 数据类 | `workorder.h` | 内存字段、`getRemainingCount()` | §4.2 |
| 日志 | `logger.*` | `LOG_*` 宏、文件轮转 | §1.3 |
| 对话框 | `workorderselectiondialog.*` | 启动恢复勾选 | §4.10 |
| 对话框 | `logdeletiondialog.*` | 按条件搜索/删除 log | §4.9 |
| 对话框 | `autoclosemessagebox.*` | 定时关闭提示框 | — |

仓库另有 `功能说明文档.md`，含 MES JSON 样例、更细的 UI 说明，可与本章对照阅读。

### 3.2 关键协作关系

**MainWindow 核心状态**（均在 `mainwindow.h`）：

| 成员 | 用途 | 详见 |
|------|------|------|
| `workOrders` | `QMap<工单号, WorkOrder*>`，界面与轮询跟踪的数据源 | §4.2 |
| `deletedWorkOrders` | 忽略名单，WS/表不再自动加回 | §4.7 |
| `m_pendingWorkOrders` | WS 并发时防重复初始化 | §4.1 |
| `m_dailyTableOrders` | 最新一次表文件解析结果，供清理保护 | §2.5、§4.8 |
| `archivePath` 等 | 自 `loadConfig` 载入 | §2.2 |

**典型事件链**（改 bug 时沿链查日志）：

1. **新 log 落盘** → `ArchivePoller` → `onWorkOrderDirectoryChanged` → 可选 `checkAndUploadOrder`（§4.4）。
2. **定时扫尾上传** → `AutoUploadManager::onTimerUpload` → `handleAutoUploadAlert` → `checkAndUploadOrderForTimer` → 可选 `performAutoCleanup` + `saveWorkOrders`（§2.4、§5.4）。
3. **表文件变更** → `reloadWorkOrderTableIfChanged` → `onNewWorkOrderReceived("TABLE", …)`（§2.5、§5.2）。

**AutoUploadManager** 与主窗分工：管理器负责 HTTP、队列、状态机；主窗负责遍历 `workOrders`、把磁盘计数同步进管理器（`setWorkOrderUploadedCount` 等）。上传参数来自 config，见 §2.4。

**WorkOrderCoordinator** 对 `ArchivePoller` 做薄封装：`configure` / `start` / `stop` / `syncTrackedOrders`；业务槽仍在 `MainWindow::onWorkOrderDirectoryChanged`。

### 3.3 按需求改代码时的入口索引

| 想改的能力 | 优先打开 | 详见 |
|------------|----------|------|
| 配置项或启动校验 | `mainwindow_config.cpp` | §2.1 |
| 轮询间隔或跟踪集合 | `archivepoller.cpp`、`mainwindow_ui_table.cpp`（`syncTrackedOrders`） | §2.3、§4.3 |
| 自动上传阈值/定时/重试 | `autouploadmanager.cpp`、`mainwindow_upload_state.cpp` | §2.4 |
| 自动清理策略 | `mainwindow_sync.cpp` | §2.4、§4.8 |
| 每日表导入 | `mainwindow_ui_docks.cpp` | §2.5 |
| WebSocket 协议或端口 | `websocketserver.cpp`、`mainwindow_websocket.cpp` | §2.6 |
| 表格列/按钮/颜色 | `mainwindow_ui_table.cpp`、`mainwindow_actions.cpp` | §4.9 |
| MES 报文或 URL | `autouploadmanager.cpp`、`mainwindow_manual_upload.cpp` | §4.5 |

### 3.4 `mainwindow.h` 与拆分原则

`MainWindow` 声明集中在一个头文件，实现按主题拆到多个 `mainwindow_*.cpp`，避免单文件过大。新增槽函数或成员时：

- 与 **配置/持久化** 相关 → `mainwindow_config.cpp` 或 `mainwindow_config_ops.cpp`；
- 与 **UI** 相关 → `mainwindow_ui_table.cpp` / `mainwindow_ui_docks.cpp`；
- 与 **用户按钮** 相关 → `mainwindow_actions.cpp`；
- 与 **自动上传回调** 相关 → `mainwindow_upload_state.cpp`。

---

## 四、核心业务规则与条件行为

本章从 **运行现象与判定条件** 归纳业务规则，便于交接人对照现场排障。各配置节 **模块任务与配置表** 见 **第二章**；**流程图** 见 **第五章**；**改代码入口** 见 **§3.3**。

### 4.1 工单进入系统的四条路径

四条路径最终都要在内存中形成 `WorkOrder`，并在 `archivePath` 下具备工单子目录（及通常的 `upload_status.json`）。差异在 **谁触发、NUM 从哪来、失败时是否弹窗**。

| 路径 | 触发 | 前置条件 | 失败/跳过 | 配置/图示 |
|------|------|----------|-----------|-----------|
| A WebSocket | 拷贝机 JSON 上报 | 不在 `deletedWorkOrders`；不在 `workOrders`；不在 `m_pendingWorkOrders`；`getWorkorderTotalCount` ≥ 0 | 无 NUM → 跳过；pending 防并发双建 | §2.6、§5.2 |
| B 手动 | 「添加工单」 | 同 A；NUM 失败可手输并写配置 | 用户取消则不建 | §2.2、§5.2 |
| C 每日表 | 表文件变更或轮询 | `TableFilePath` 非空；解析成功 | 见 §2.5 | §5.2 |
| D 快照恢复 | 启动 `loadPreviousWorkOrders` | 非 `--noload`；JSON 合法 | 无效 JSON 删文件；加载后 **删 JSON** | §1.5、§4.10、§5.2 |

**登记后共性**（代码路径一致）：`checkAndCreateOrderFolder` → `checkAndCreateUploadStatusFile` → 扫盘（`processWorkOrderFiles` 或 `processExistingFiles`）→ `updateTable` → 该单进入归档轮询跟踪集（未暂停时）。实现见 §3.1 `mainwindow_websocket.cpp` / `mainwindow_config.cpp`。

### 4.2 磁盘目录与计数定义

目录布局与 `ArchiveFolder`、`CompletedFolderName` 的关系见 **§2.2、§2.4**。单工单结构：

```
archivePath/<工单号>/
  *.log                 # 待自动上传（手动上传也读此目录）
  upload_status.json    # 每 SSD 是否已传（布尔）
  overlog/*.log         # 溢出区
  completed/*.log       # 自动上传成功后移入（目录名见 §2.4）
```

| 界面字段 | 计算方式 | 代码要点 |
|----------|----------|----------|
| **总数** | `NUM.txt` 或旧 INI | `getWorkorderTotalCount`，§2.2 |
| **已完成** | 根 + overlog + completed 的 `.log` 数 | `onWorkOrderDirectoryChanged`、`countAllLogFilesInOrderFolder` |
| **已上传** | **completed** 目录文件数 | `updateUploadedCountFromCompleted` |
| **剩余** | `totalCount - completedCount - failedCount` | `workorder.h` `getRemainingCount()` |

**两套状态来源**：界面「已上传」以 **磁盘 completed** 为准；`upload_status.json` 的 `logs{ssd:bool}` 用于登记与部分逻辑，可能与 completed 短期不一致，**60 秒对盘**（§4.6）会纠偏。

**溢出**：对盘时发现 `completedCount > totalCount` → `showOverflowAlert`。**更新总数** → `checkAndMoveOverlogFiles`（§3.1 `mainwindow_actions.cpp`）。

### 4.3 暂停计数与归档跟踪

操作员通过行内「暂停/继续」切换 `WorkOrder::isCountingStopped`（§4.9）。

| 状态 | 对归档轮询 | 对定时遍历上传 | 对阈值上传 |
|------|------------|----------------|------------|
| 进行中 | **跟踪**（`syncTrackedOrders` 包含） | **参与** | 目录变化且开关打开时可触发 |
| 已暂停 | **不跟踪** | **跳过** | 仍可能因历史跟踪或槽逻辑调用 `checkAndUploadOrder` |

轮询机制详见 **§2.3**；若现场「暂停后仍自动传」，查 §2.4 `EnableAutoUpload` 与 §4.4 阈值路径。

### 4.4 归档轮询 → UI → 阈值上传

模块任务见 **§2.3**；流程图见 **§5.3**。规则摘要：

1. 仅 **已登记且未暂停** 工单参与快照（§4.3）。
2. `onWorkOrderDirectoryChanged` 在 **已完成数变化** 时更新 UI；新根目录 `.log` 写入 `upload_status.json`（`logs[ssd]=false`）。
3. 若 `EnableAutoUpload=true`（§2.4）：调用 `checkAndUploadOrder`，须同时满足 **主目录待传数 ≥ BatchSize**、**NUM 仍有剩余上传额度**（`shouldUploadOrder`、`getLogFilesForUpload`）。

定时遍历上传与阈值上传并行存在，见 **§2.4、§5.4**。

### 4.5 MES 上传：自动 vs 手动

自动上传配置与双触发见 **§2.4**；HTTP URL **不在 ini**，见 §2.4 文末。

| 项目 | 自动上传 | 手动上传 |
|------|----------|----------|
| 触发 | 阈值 + `TimerInterval` | 行内「上传」 |
| 待传文件 | 主目录 `.log` | 主目录 `.log` |
| 成功后 | **移入** `CompletedFolderName` | **不移动** |
| Remarks / UserNo | `CopySSD OK` / `60024946` | `te-test` / `60054618` |
| 开关 | `EnableAutoUpload` | 无总开关 |

组批与状态机（阈值可抢占定时、超额按时间裁最旧文件）见 `autouploadmanager.cpp`，§3.3。MES JSON 字段样例见仓库 `功能说明文档.md`。

### 4.6 周期对盘（60 秒）

间隔为 **硬编码 60 秒**，见 **§2.7**（非 `config.ini`）。

`syncAllWorkOrderCounts`（`mainwindow_sync.cpp`）：逐单重算已完成/已上传 → 有变则 `updateTable` → **始终** `saveWorkOrders()`。**不**在此直接做自动清理（清理在定时上传链尾，§4.8）。用于缓解 UNC 共享盘延迟导致的计数漂移。

### 4.7 忽略名单 `deletedWorkOrders`

防止「删了又会被 WS/表自动加回」：

| 操作 | 名单 |
|------|------|
| 手动删除（可选） | 插入 |
| 手动添加同名 | **移除** |
| 自动清理 | 插入 |

与 WebSocket、每日表联动的过滤见 **§2.5、§2.6** 及 `onNewWorkOrderReceived`。

### 4.8 自动清理（配置驱动）

模块任务与 `EnableAutoCleanup` / `AutoCleanupThreshold` / `DailyTablePriority` 见 **§2.4、§2.5**；流程图 **§5.5**。

**触发**：`autoCleanupMode > 0` 且 `workOrders.size() > AutoCleanupThreshold`；入口多在 `handleAutoUploadAlert` 定时遍历结束后。`performAutoCleanup` 内 **先** `reloadWorkOrderTableIfChanged(false)`。

**单工单可删**（须全部满足）：不在表保护名单（§2.5）；`completedCount == uploadedCount`；`totalCount > 0`；且模式 1 要求 `uploadedCount == totalCount`，或模式 >1 要求 `completedCount > totalCount - mode`（详见 §2.4 模式表）。

**效果**：仅删 **内存** 对象，**不删** `archivePath` 下目录；并 `deletedWorkOrders.insert`。

### 4.9 界面与人工操作

主界面无独立 `[Settings]` 生效项（Language/Theme 未接入，§2.1）。表格与按钮在 `mainwindow_ui_table.cpp` / `mainwindow_actions.cpp` 实现。

| 功能 | 规则摘要 |
|------|----------|
| 表格 9 列 | 工单号、已完成、已上传、总数、剩余、失败、重复、状态、操作 |
| 行色 | 灰=暂停；红=溢出；绿=完成且已传=总数；黄=剩余≤10%；白=正常 |
| 更新总数 | 重读 NUM/INI（§2.2），`checkAndMoveOverlogFiles`，刷新管理器计数 |
| 删除特定 Log | `LogDeletionDialog` |
| 查看溢出 | 打开 `overlog/` |
| 消息 Dock | 约 100 条带时间戳 |
| 连接 Dock | 已注册 `machineId`（§2.6） |

### 4.10 `workorders.json` 快照

| 项目 | 说明 |
|------|------|
| 保存字段 | `orderNumber`、`totalCount`、`completedCount`、`duplicateCount`、`isCountingStopped` |
| 写入时机 | 退出、60s 对盘后、定时遍历链末尾（§1.6、§4.6） |
| 恢复后文件 | 正常流程 **删除** JSON；`--noload` 保留不读（§1.5） |
| 空列表 | `saveWorkOrders` 删除文件 |

实现：`saveWorkOrders` / `loadPreviousWorkOrders`（§3.1 `mainwindow_config.cpp`）。

### 4.11 交接排障速查

| 现象 | 优先查 | 详见 |
|------|--------|------|
| 程序起不来 | `ArchiveFolder`、NUM 配置路径 | §2.1、§2.2 |
| WS 工单不进表 | 端口、NUM、`deletedWorkOrders` | §2.6、§4.7 |
| 有 log 不传 | `EnableAutoUpload`、`BatchSize`、NUM 已满 | §2.4、§4.4 |
| 传了计数不对 | `CompletedFolderName`、等 60s | §2.4、§4.6 |
| 计划单被清掉 | `DailyTablePriority`、表路径 | §2.5、§4.8 |
| Duplicate/密码无效 | 未接入 | §2.1 |
| 改逻辑不知找谁 | 入口索引 | §3.3 |

### 4.12 日志与现场取证

- 日志路径与轮转：§1.3；实现 `logger.*`（§3.1）。
- 自动上传相关检索关键字：`[MES][自动上传]`、`[MES][手动上传]`（`autouploadmanager.cpp`、`mainwindow_manual_upload.cpp`）。
- 归档轮询：`ArchivePoller`、`workOrderDirectoryChanged`。
- 清理：`performAutoCleanup`、`cleanupCompletedWorkOrders`。

建议交接时保留一份 **现场 `config.ini` 副本** 与 **问题时段 log**，对照本章与第二章配置表即可复现大部分行为。

---

## 五、业务逻辑图（Mermaid / draw.io）

本章用 Mermaid 画 **流程与调用关系**，文字规则以 **第四章** 为准，配置含义以 **第二章** 为准。阅读建议：先 **§5.0 总览**，再按问题跳到分图。

| 分图 | 对应章节 | 适合场景 |
|------|----------|----------|
| §5.0 总图 | §1.4、§4 全文 | 新人全貌、评审架构 |
| §5.1 启动 | §1.4、§1.5、§2.1、§4.10 | 启动失败、恢复工单 |
| §5.2 工单接入 | §2.2、§2.5、§2.6、§4.1 | 单不进表、表/W S 导入 |
| §5.3 归档轮询 | §2.3、§4.4 | 计数不刷新、阈值不传 |
| §5.4 自动上传 | §2.4、§4.5、§4.6 | MES、定时扫尾 |
| §5.5 自动清理 | §2.4、§2.5、§4.8 | 内存单过多、计划单被清 |

**§5.0** 为端到端总图；**§5.1～§5.5** 为模块级分图（便于单独导出或嵌入 PPT）。节点写法统一：**业务说明｜关键函数：…**（全角 **｜** 分隔），**不写 HTML**，避免 draw.io 导入出现裸标签（见 §6）。各图可粘贴到 GitHub、VS Code 或 draw.io 的 Mermaid 插件。

### 5.0 完整业务逻辑总图（功能 + 关键函数）

**说明**：箭头表示主流程与控制/数据依赖；定时器、信号槽为「周期/事件」驱动。节点统一为 **「业务说明｜关键函数：…」** 两段（中间用全角 **｜** 分隔），**不使用 HTML**（如 `<b>`、`<br/>`），以便 GitHub / VS Code 与 **draw.io Mermaid 插件** 都把标签当纯文本显示一致，避免导入后出现裸标签。

**主图版式**：子图按时间轴编号（①→⑩）；启动仍为一条竖链；四条工单路径用 **实线** 连到来源节点以减少虚线交叉；上传两条支路汇入同一 HTTP 节点。

```mermaid
flowchart TB
    subgraph S0["① 进程入口"]
        N0["创建 QApplication 与 MainWindow，进入事件循环；进程与主窗口生命周期一致。｜关键函数：main"]
        N0a["命令行：--autoload 无弹窗全量恢复 workorders.json；--noload 不加载并保留 JSON；冲突时以更保守的「不加载」为准。｜关键函数：MainWindow 构造内 QCoreApplication::arguments"]
        N0 --> N0a
    end

    subgraph S1["② 构造阶段（顺序与源码一致）"]
        N1["按日落盘日志，支撑现场与远程交接排障。｜关键函数：initLogger"]
        N2["读取 Path、ArchivePoll、AutoUpload、WorkOrderSync 等；对归档根与工单根做轻量可达性探测（非全量枚举）。｜关键函数：loadConfig、validateNetworkPath"]
        N3["绑定归档轮询根与间隔；之后仅对已登记工单子目录做快照轮询。｜关键函数：WorkOrderCoordinator::configure、ArchivePoller::setIntervalMs、setArchivePath"]
        N4["表格、工具栏、Dock；所有人机入口的容器。｜关键函数：setupUI、updateTable"]
        N5["WebSocket 服务端监听端口，接收拷贝机新工单等消息。｜关键函数：setupWebSocketServer、WebSocketServer::start"]
        N6["按 AutoUpload 配置批量、重试与定时遍历，对接 MES。｜关键函数：setupAutoUploadManager、AutoUploadManager::startTimerUpload"]
        N7["消息与连接列表等 Dock，展示运行态反馈。｜关键函数：setupMessagesDock、setupConnectionsDock"]
        N8["定时同步各单磁盘计数；可选监视/轮询每日工单表文件。｜关键函数：setupSyncTimer、syncAllWorkOrderCounts、setupWorkOrderTableMonitor、reloadWorkOrderTableIfChanged"]
        N9["可选从 workorders.json 恢复（弹窗勾选或命令行等价）；成功后按现逻辑删除 JSON。｜关键函数：loadPreviousWorkOrders、loadSingleWorkOrder、processExistingFiles"]
        N10["启动归档轮询：周期比对根/overlog/completed 下 log 数，变化则发聚合信号。｜关键函数：WorkOrderCoordinator::start、ArchivePoller::onTimeout、readSnapshot"]
        N0a --> N1 --> N2 --> N3 --> N4 --> N5 --> N6 --> N7 --> N8 --> N9 --> N10
    end

    subgraph S2["③ 工单四条路径 → 落盘与内存"]
        P1["A WebSocket：过滤删除名单与重复/待初始化；读 NUM 得总片数；建归档子目录与 upload_status；延迟扫盘后实例化工单。｜关键函数：onNewWorkOrderReceived、initializeNewWorkOrder、checkAndCreateOrderFolder、checkAndCreateUploadStatusFile、processWorkOrderFiles"]
        P2["B 手动：对话框录入工单号并必要时写 NUM；与 A 共用扫盘与状态合并。｜关键函数：onAddWorkOrder、getWorkorderTotalCount、updateWorkorderConfig、processWorkOrderFiles"]
        P3["C 每日/紧急表：解析行内工单号后复用 WS 登记入口；由定时器或可选文件监视驱动。｜关键函数：reloadWorkOrderTableIfChanged、parseWorkOrderTableFile、onNewWorkOrderReceived"]
        P4["D 快照 JSON：勾选或全量恢复后逐单对齐磁盘与计数。｜关键函数：loadPreviousWorkOrders、loadSingleWorkOrder、processExistingFiles"]
        N5 --> P1
        N4 --> P2
        N8 --> P3
        N9 --> P4
    end

    subgraph S3["④ 内存与 upload_status.json"]
        M1["QMap 工单号→WorkOrder；幂等扫盘防重复 new；pending 集防 WS 并发重复初始化。｜关键函数：processWorkOrderFiles、updateUploadedCountFromCompleted、syncTrackedOrders"]
        M2["每单 JSON 记录各 SSD 是否已传 completed；扫盘、上传回写与部分 UI 共用。｜关键函数：readUploadStatus、saveUploadStatus、handleNewLogFile、updateUploadStatus"]
        P1 --> M1
        P2 --> M1
        P3 --> M1
        P4 --> M1
        M1 --> M2
    end

    subgraph S4["⑤ 归档变化（QTimer 快照）"]
        R1["对已登记目录统计各区域 log 数并与上一快照比对。｜关键函数：ArchivePoller::onTimeout、readSnapshot"]
        R2["合并本周期变更后一次性发射，避免槽内重入修改跟踪集合。｜关键函数：orderFolderChanged、workOrderDirectoryChanged"]
        R3["刷新表与计数、必要时更新 upload_status；达条件可走阈值上传判定。｜关键函数：onWorkOrderDirectoryChanged、checkAndUploadOrder"]
        N10 --> R1 --> R2 --> R3
        M1 -.跟踪集.-> R1
    end

    subgraph S5["⑥ MES 自动上传"]
        U1["阈值/事件路径：待传量达批条件时组批；受 NUM 剩余、状态机与裁剪/排序策略约束。｜关键函数：checkAndUploadOrder、shouldUploadOrder、canProcessWorkOrder、processBatchUpload、addUploadTask、getLogFilesForUpload"]
        U2["定时广播：管理器定时信号驱动主窗遍历各单；链尾可触发清理与 saveWorkOrders。｜关键函数：onTimerUpload、handleAutoUploadAlert、checkAndUploadOrderForTimer"]
        U3["HTTP POST JSON；成功迁入 completed；失败重试/报警；回调刷新已传计数。｜关键函数：startUpload、handleUploadFinished、moveFilesToCompleted、handleAutoUploadBatchSuccess"]
        R3 --> U1
        M2 -.待传状态.-> U1
        N6 --> U2
        U1 --> U3
        U2 --> U3
    end

    subgraph S6["⑦ 周期对盘与 workorders.json"]
        K1["约每分钟从磁盘重算计数，纠正 UNC 下内存与自动上传侧漂移。｜关键函数：syncAllWorkOrderCounts、countAllLogFilesInOrderFolder、countCompletedLogFiles、setWorkOrderUploadedCount"]
        K2["定时链末尾、同步后及析构时写 workorders.json，降低异常退出丢单。｜关键函数：saveWorkOrders"]
        N8 --> K1
        U2 --> K2
        K1 --> K2
    end

    subgraph S7["⑧ 自动清理（超阈值 + 表优先）"]
        C1["开启清理且内存单数超阈值；进入前刷新每日表缓存。｜关键函数：performAutoCleanup、reloadWorkOrderTableIfChanged"]
        C2["按 DailyTablePriority 与各 AutoCleanup 模式判断是否移出内存；deleted 名单防 WS 再次加回。｜关键函数：cleanupCompletedWorkOrders"]
        K2 --> C1
        U2 --> C1
        C1 --> C2
    end

    subgraph S8["⑨ 人工并行入口"]
        H1["删单、可选删盘、忽略名单。｜关键函数：onDeleteWorkOrder"]
        H2["手改 NUM、搬运 overlog，与总数对齐并可触发上传检查。｜关键函数：onUpdateTotal、readNumTxtFile、checkAndMoveOverlogFiles、updateAllCountsForOrder"]
        H3["手工上传：自行组包与解析响应（与自动队列并存）。｜关键函数：onUpload、uploadLogFiles、handleUploadResponse"]
        M1 --> H1
        M1 --> H2
        M1 --> H3
    end

    subgraph S9["⑩ 退出"]
        E1["析构：saveWorkOrders 后停轮询/WS/上传任务并释放资源。｜关键函数：~MainWindow、saveWorkOrders、stop、stopAllTasks、qDeleteAll"]
        K2 --> E1
        C2 --> E1
    end
```

### 5.1 启动与初始化总览

与 `MainWindow` 构造函数顺序一致（文字说明见 **§1.4**；配置加载见 **§2.1**；命令行见 **§1.5**）。

```mermaid
flowchart TD
    A["进程入口：创建 Qt 应用与主窗口，进入事件循环。｜关键函数：main"]
    B["主窗口构造：按固定顺序拉起各子系统，失败或缺省行为以现有源码为准（日志中可见）。｜关键函数：MainWindow::MainWindow"]
    C["日志子系统：按日期写入 logs/，便于与现场时间对齐排障。｜关键函数：initLogger"]
    D["读入 config.ini：Path、ArchivePoll、AutoUpload、WorkOrderSync、EnableAutoCleanup 等；并对归档根、工单根等做轻量可达性校验。｜关键函数：loadConfig、validateNetworkPath"]
    E["归档协调：把归档根路径与轮询间隔交给 WorkOrderCoordinator / ArchivePoller，后续只跟踪已登记子目录。｜关键函数：WorkOrderCoordinator::configure、ArchivePoller::setArchivePath、setIntervalMs"]
    F["连接目录变化信号到主槽，归档快照变化由此进入 UI 与上传链路。｜关键函数：connect workOrderDirectoryChanged → onWorkOrderDirectoryChanged"]
    G["主界面：表格、工具栏、Dock 布局。｜关键函数：setupUI"]
    H["WebSocket 服务端：绑定端口，等待拷贝机连接。｜关键函数：setupWebSocketServer、WebSocketServer::start"]
    I["自动上传管理器：读取 AutoUpload 节并启动内部定时与状态。｜关键函数：setupAutoUploadManager"]
    J["人机反馈 Dock：消息列表、已连接设备列表等。｜关键函数：setupMessagesDock、setupConnectionsDock"]
    K["周期任务：同步各单磁盘计数的定时器；可选每日工单表 QFileSystemWatcher + 轮询。｜关键函数：setupSyncTimer、setupWorkOrderTableMonitor"]
    L{"是否从 workorders.json 恢复？"}
    L1["默认：弹窗勾选要恢复的单；读入后按现逻辑删除 JSON。｜关键函数：loadPreviousWorkOrders、WorkOrderSelectionDialog"]
    L2["--autoload：无弹窗，JSON 内工单全量恢复。｜关键函数：loadPreviousWorkOrders"]
    L3["--noload：跳过恢复，保留 JSON 不删。｜关键函数：loadPreviousWorkOrders 分支"]
    M["启动归档轮询定时器：对已登记工单开始周期性快照比对。｜关键函数：WorkOrderCoordinator::start、ArchivePoller::onTimeout"]
    A --> B --> C --> D --> E --> F --> G --> H --> I --> J --> K --> L
    L -->|默认| L1 --> M
    L -->|--autoload| L2 --> M
    L -->|--noload| L3 --> M
```

### 5.2 工单接入路径（WebSocket / 手动 / 每日表 / 恢复）

四类路径规则见 **§4.1**；路径与 NUM 配置见 **§2.2**；WebSocket / 表见 **§2.6、§2.5**。WebSocket / 表 / 手动新单走 `onNewWorkOrderReceived` → `initializeNewWorkOrder` → `processWorkOrderFiles`；快照恢复走 `loadSingleWorkOrder` → `processExistingFiles`（§4.10）。

```mermaid
flowchart TB
    subgraph WS["WebSocket 路径"]
        W1["服务端接受连接与消息帧，将新工单号等事件送到主窗口槽。｜关键函数：WebSocketServer、相关信号槽"]
        MW1["新工单入口：删除名单、重复单、pending 防抖；读取 NUM 或旧配置得总片数。｜关键函数：onNewWorkOrderReceived、getWorkorderTotalCount"]
        MW4["在归档根下建子目录与 upload_status.json；用单次 QTimer 延迟扫盘，减轻与拷贝机写入的竞态。｜关键函数：initializeNewWorkOrder、checkAndCreateOrderFolder、checkAndCreateUploadStatusFile"]
        MW6["枚举磁盘 log、合并/修正 upload_status、刷新 UI 与归档跟踪集合。｜关键函数：processWorkOrderFiles"]
        W1 --> MW1 --> MW4 --> MW6
    end

    subgraph MANUAL["手动路径"]
        M1["用户在界面输入工单号并确认添加；必要时写 NUM。｜关键函数：onAddWorkOrder、updateWorkorderConfig"]
        M1 --> MW4
    end

    subgraph TABLE["每日/紧急表路径"]
        T1["监视或轮询表文件，解析每行工单号后复用与 WS 相同的登记入口。｜关键函数：reloadWorkOrderTableIfChanged、parseWorkOrderTableFile"]
        T1 --> MW1
    end

    subgraph RESTORE["workorders.json 恢复路径"]
        R0["读 JSON 列表，按勾选或 autoload 逐单构造内存对象。｜关键函数：loadPreviousWorkOrders、loadSingleWorkOrder"]
        LSW["异步对齐磁盘文件与计数，与新单扫盘共用部分文件侧逻辑。｜关键函数：processExistingFiles"]
        R0 --> LSW
    end
```

### 5.3 归档轮询 → 主窗口响应与阈值上传

模块与 `IntervalMs` 见 **§2.3**；阈值条件见 **§4.4**；与 §5.4 定时遍历互补。

```mermaid
flowchart TD
    P["定时器超时入口：驱动一轮快照读取与比对。｜关键函数：ArchivePoller::onTimeout"]
    S["对每个已跟踪工单统计根/overlog/completed 下各 SSD 的 log 数并与上次快照比较。｜关键函数：readSnapshot、内部 diff 逻辑"]
    E["若有变更：聚合本周期涉及工单后发射信号，经协调器转到主窗口。｜关键函数：orderFolderChanged、workOrderDirectoryChanged"]
    C["主槽：更新内存计数、必要时写 upload_status、刷新表格。｜关键函数：onWorkOrderDirectoryChanged"]
    AUM{"自动上传已启用？"}
    CHK["阈值路径：结合批量大小、NUM 剩余、状态机等决定是否组批（与定时遍历共用后续网络层）。｜关键函数：checkAndUploadOrder、shouldUploadOrder、canProcessWorkOrder"]
    X["本周期仅刷新 UI，不触发阈值上传分支。｜关键函数：onWorkOrderDirectoryChanged 早退路径"]
    P --> S --> E --> C --> AUM
    AUM -->|是| CHK
    AUM -->|否| X
```

### 5.4 自动上传与 MES（定时遍历与批次）

配置与双触发见 **§2.4**；自动/手动差异见 **§4.5**；60s 对盘与 `saveWorkOrders` 见 **§4.6**。

```mermaid
flowchart TD
    T["内部定时器到期：发出遍历上传类信号。｜关键函数：AutoUploadManager::onTimerUpload、startTimerUpload"]
    H["主窗口槽：遍历内存工单列表，对每单调用定时版上传检查。｜关键函数：handleAutoUploadAlert、checkAndUploadOrderForTimer"]
    LOOP["满足条件则组批、入队或直接触发网络上传任务。｜关键函数：processBatchUpload、addUploadTask、getLogFilesForUpload"]
    POST["组装业务 JSON，HTTPS/HTTP POST 至 MES；处理网络错误与业务错误码。｜关键函数：startUpload、QNetworkAccessManager"]
    FIN["上传完成回调：成功则迁移 log、更新 upload_status 与 UI；失败则重试策略或记录报警。｜关键函数：handleUploadFinished、moveFilesToCompleted、handleAutoUploadBatchSuccess"]
    CLN{"自动清理开启且内存单数超阈值？"}
    PC["进入清理：先刷新每日表再按规则删内存单。｜关键函数：performAutoCleanup、cleanupCompletedWorkOrders"]
    SKIP["本周期不触发清理。｜关键函数：performAutoCleanup 前置条件不满足"]
    T --> H --> LOOP --> POST --> FIN
    H --> CLN
    CLN -->|是| PC
    CLN -->|否| SKIP
```

### 5.5 自动清理策略（与每日表优先级）

清理模式与阈值见 **§2.4**；表内保护见 **§2.5**；业务规则见 **§4.8**。

```mermaid
flowchart TD
    START["入口：多在定时上传链末尾调用，也可由其他定时逻辑触发。｜关键函数：performAutoCleanup"]
    R["重新加载每日表文件到内存集合，供「表内优先」判断。｜关键函数：reloadWorkOrderTableIfChanged"]
    M{"EnableAutoCleanup（autoCleanupMode）为 0？"}
    X["等价关闭自动清理，直接返回。｜关键函数：performAutoCleanup"]
    N{"内存工单数是否大于 AutoCleanupThreshold？"}
    C["逐单评估是否满足删除条件，并维护 deleted 等名单防再加回。｜关键函数：cleanupCompletedWorkOrders"]
    D{"DailyTablePriority=1 且该单在每日表集合中？"}
    SKIP["保留该单：开启表优先时不因仅磁盘完成而清理。｜关键函数：cleanupCompletedWorkOrders"]
    EQ{"completedCount 与 uploadedCount 是否一致？"}
    SKIP2["不一致则保留：避免上传未完成被误删。｜关键函数：cleanupCompletedWorkOrders"]
    MODE{"autoCleanupMode 取值"}
    STRICT["模式 1：通常要求已上传达到 NUM 总数等严格条件后才可删。｜关键函数：cleanupCompletedWorkOrders"]
    RELAX["模式大于 1：允许与总数存在由模式控制的缺口（「近完成」可删）。｜关键函数：cleanupCompletedWorkOrders"]
    START --> R --> M
    M -->|是| X
    M -->|否| N
    N -->|否| X
    N -->|是| C --> D
    D -->|是| SKIP
    D -->|否| EQ
    EQ -->|否| SKIP2
    EQ -->|是| MODE
    MODE -->|1| STRICT
    MODE -->|>1| RELAX
```

---

## 六、Draw.io 导入说明

本章说明如何把 **第五章** 的 Mermaid 转为可编辑矢量图，用于培训或打印。节点文字规则与第五章一致。

### 6.1 基本步骤

1. 打开 [draw.io](https://app.diagrams.net/) / diagrams.net 桌面版。  
2. 菜单 **调整图形 → 插入 → 高级 → Mermaid**（不同版本文案可能为「Arrange → Insert → Advanced → Mermaid」）。  
3. 从手册复制 **§5.0** 或 **§5.1～§5.5** 中某一个 ` ```mermaid ` 代码块，**去掉首尾围栏行** 后粘贴。  
4. 生成后 **解组**（如需改字体/颜色），拖拽排版；大图可 **拆成多页** 或按子图裁剪导出 PNG/SVG。

### 6.2 选型建议

| 用途 | 推荐粘贴 |
|------|----------|
| 给领导/新人讲全貌 | §5.0 |
| 讲启动与恢复 | §5.1（对照 §1.4、§4.10） |
| 讲拷贝机/计划表建单 | §5.2（对照 §4.1） |
| 讲计数与自动传 | §5.3 + §5.4 |
| 讲内存清理 | §5.5（对照 §4.8） |

### 6.3 常见问题

- **节点里出现 `<b>`、`<br/>` 原文**：draw.io 的 Mermaid 导入常把标签当纯文本，**不渲染 HTML**；属工具限制，见第五章说明。当前手册已改用 **「说明｜关键函数：…」**，一般不应再出现裸标签。  
- **图太挤**：优先用分图 §5.1～§5.5，或对 §5.0 解组后手动拉开间距。  
- **语法报错**：首行若为 `flowchart TB`，可改为 `graph TB`（语义等价）。  
- **与代码不一致**：以 **第四章 + 第二章** 为准更新 Mermaid 后重新导入。

### 6.4 与其它章节关系

- 图中 **关键函数** 的详细职责 → **§3.1、§3.3**  
- 图中 **条件分支** 的配置依据 → **第二章** 对应节  
- 现场排障不依赖图 → **§4.11**

---

## 七、关键函数速查（交接用）

下表按 **业务场景** 列出首要入口函数；完整调用链见 **§3.2、§5.0**。改配置行为时先查 **第二章**，改逻辑时结合 **§3.3** 打开文件。

### 7.1 启动、配置与持久化

| 场景 | 函数 | 文件 | 详见 |
|------|------|------|------|
| 读 config.ini | `loadConfig` | `mainwindow_config.cpp` | §2.1 |
| 校验 UNC/本地路径 | `validateNetworkPath` | 同上 | §2.2 |
| 读工单总数 NUM | `getWorkorderTotalCount` | 同上 | §2.2 |
| 写回 NUM / 旧 INI | `updateWorkorderConfig` | `mainwindow_config_ops.cpp` | §2.2 |
| 启动恢复工单 | `loadPreviousWorkOrders` / `loadSingleWorkOrder` | `mainwindow_config.cpp` | §4.10、§1.5 |
| 保存会话快照 | `saveWorkOrders` | 同上 | §4.10、§1.6 |
| 恢复后扫盘 | `processExistingFiles` | 同上 | §5.2 |

### 7.2 工单登记与 WebSocket

| 场景 | 函数 | 文件 | 详见 |
|------|------|------|------|
| WS 新单入口 | `onNewWorkOrderReceived` | `mainwindow_websocket.cpp` | §4.1、§2.6 |
| 建目录与延迟扫盘 | `initializeNewWorkOrder` | 同上 | §5.2 |
| 扫盘建内存单 | `processWorkOrderFiles` | 同上 | §4.2 |
| 手动添加 | `onAddWorkOrder` | `mainwindow_actions.cpp` | §4.1 |
| WS 服务启动 | `WebSocketServer::start` | `websocketserver.cpp` | §2.6 |

### 7.3 归档、同步与清理

| 场景 | 函数 | 文件 | 详见 |
|------|------|------|------|
| 轮询超时 | `ArchivePoller::onTimeout` | `archivepoller.cpp` | §2.3、§5.3 |
| 更新跟踪工单集 | `WorkOrderCoordinator::syncTrackedOrders` | `workordercoordinator.cpp` | §4.3 |
| 目录变化处理 | `onWorkOrderDirectoryChanged` | `mainwindow_actions.cpp` | §4.4 |
| 60s 全量对盘 | `syncAllWorkOrderCounts` | `mainwindow_sync.cpp` | §4.6、§2.7 |
| 自动清理入口 | `performAutoCleanup` | 同上 | §4.8 |
| 逐单清理判定 | `cleanupCompletedWorkOrders` | 同上 | §2.4、§5.5 |

### 7.4 上传与每日表

| 场景 | 函数 | 文件 | 详见 |
|------|------|------|------|
| 阈值上传检查 | `AutoUploadManager::checkAndUploadOrder` | `autouploadmanager.cpp` | §2.4、§4.4 |
| 定时遍历上传 | `checkAndUploadOrderForTimer` | 同上 | §2.4、§5.4 |
| 定时遍历主窗槽 | `handleAutoUploadAlert` | `mainwindow_upload_state.cpp` | §4.6、§4.8 |
| 上传状态 JSON | `readUploadStatus` / `saveUploadStatus` | 同上 | §4.2 |
| 手动上传 | `onUpload` / `uploadLogFiles` | `mainwindow_manual_upload.cpp` | §4.5 |
| 刷新每日表 | `reloadWorkOrderTableIfChanged` | `mainwindow_ui_docks.cpp` | §2.5 |

### 7.5 UI

| 场景 | 函数 | 文件 | 详见 |
|------|------|------|------|
| 刷新整张表 | `updateTable` | `mainwindow_ui_table.cpp` | §4.9 |
| 暂停/继续计数 | `onStopCounting` | `mainwindow_actions.cpp` | §4.3 |
| 更新总数 | `onUpdateTotal` | 同上 | §4.2 |

---

## 八、修订记录与维护约定

### 8.1 文档版本约定

- 本手册与仓库 **当前实现** 同步维护；若只改代码未改手册，以代码为准。
- 更细的 MES 报文、UI 截图级说明见 `功能说明文档.md`；本手册侧重 **交接、配置与条件规则**。

### 8.2 改动代码时的同步清单

| 改动类型 | 建议更新章节 |
|----------|----------------|
| 新增/删除 `config.ini` 键 | §2 对应节、§2.8 速查、§4.11 |
| 改启动/退出流程 | §1.4、§1.6、§5.0～§5.1 |
| 改工单接入或 NUM 逻辑 | §2.2、§4.1、§5.2 |
| 改轮询/对盘 | §2.3、§2.7、§4.4、§4.6、§5.3 |
| 改自动上传/清理 | §2.4、§2.5、§4.5、§4.8、§5.4～§5.5 |
| 改 WebSocket | §2.6、§4.1、§5.2 |
| 新增主要函数 | §3.1、§7、§5 节点中的关键函数名 |

### 8.3 修订历史

| 日期 | 说明 |
|------|------|
| （随仓库维护填写） | 初版：章节 1～8 + Mermaid §5.0～§5.5；第二章按模块任务+规则结构；各章交叉引用 §2.x～§5.x |
