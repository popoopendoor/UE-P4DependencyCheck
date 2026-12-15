# UE-P4DependencyCheck

[![Unreal Engine](https://img.shields.io/badge/Unreal%20Engine-5.6-blue)](https://www.unrealengine.com/)
[![Platform](https://img.shields.io/badge/Platform-Win64-lightgrey)]()
[![License](https://img.shields.io/badge/License-MIT-green)](LICENSE)

一个用于 **Unreal Engine 5（Win64 编辑器）** 的 **Perforce (P4) 资源依赖检查与变更单整理插件**。

在内容浏览器中右键任意资源即可递归扫描所有项目内依赖（`.uasset` / `.umap`），自动核对每个依赖文件在 Perforce 中的实际状态（未入库、在 Default 或其他变更单、他人签出、版本落后、未保存修改、重定向器、本地修改未签出等），并支持一键批量添加/移入目标变更单或预览修复重定向器，避免提交漏文件导致团队工程引用丢失。

---

## 核心特性

### 1. 全面的递归依赖与 P4 状态校验
- 基于 UE `AssetRegistry` 递归追踪项目 `Content` 及项目插件内的完整依赖图与引用链。
- 复用 UE 编辑器配置中的 Perforce 服务器 / 用户 / 工作区设置，通过 `p4 fstat` + 本地文件 MD5 摘要校验精准识别：
  - **可处理项**：`未入库`（可 `p4 add`）、`在 Default` / `其他变更单`（可 `p4 reopen`）
  - **需先处理的编辑器项**：`未保存`（内存中存在未保存改动）、`重定向器`（`UObjectRedirector`）
  - **阻塞告警项**：`他人签出`、`版本落后` / `未同步`、`本地缺失` / `引用丢失`、`本地修改未签出`

### 2. 简约苹果风格与 UE5 原生默认配色
- **编辑器原生主题融合**：全面使用 UE5 默认 `FStyleColors` 调色板与克制的单色文字层级，去除高饱和多色块干扰，仅保留主操作按钮使用系统强调色。
- **顶部极简总览与分段控制**：左侧以低饱和度摘要展示工作区与数量统计，右侧采用 Apple 风格分段控制器（`需关注` / `可移入` / `重定向器` / `未保存` / `全部`）一键切换视图。
- **极简状态圆点与多列排序**：状态列使用 7px 矢量语义圆点（正常 / 需关注 / 阻塞）配合默认前景色文字，支持按严重度、资源名、变更单排序；悬浮在禁用复选框上可查看不可移入的具体原因。
- **实时搜索与高效批量操作**：
  - 内置 `SSearchBox` 实时匹配资源名、路径、类型、状态及变更单号。
  - 支持表头三态全选、「全选可移入」「全选重定向器」「清空勾选」以及右键按同一变更单批量勾选。
  - 支持在面板内直接**新建空变更单**（支持回车快速创建，变更单下拉列表按编号倒序排列）。
  - 支持一键保存依赖链中的**未保存资源**并在保存后自动刷新检查结果。
- **可拖拽详情面板 & 可点击引用链**：列表与底部详情区可通过 `SSplitter` 自由调整高度；引用链以清爽缩进层级展示，**点击任意节点可直接跳转定位**，支持双击定位到内容浏览器、行内快速打开资源及右键复制路径 / 引用链。

### 3. 安全设计（不会自动提交）
- 所有 P4 写操作均需明确二次确认弹窗，**绝不会执行 `p4 submit`**。
- 执行 `add` / `reopen` 前会重新校验每个文件的最新 P4 状态与本地快照是否一致，若状态发生变化将中止操作并提示刷新，避免误操作。
- 修复重定向器前会预览所有可能受影响的引用方（含未选中资源及未保存标记），并交由 UE 原生 `FixupReferencers` 流程安全处理。

---

## 环境要求

- **Unreal Engine**：5.6（Win64 Editor，源码亦兼容相近 UE5 版本重新编译）
- **Perforce**：本机 `PATH` 中需可调用 `p4.exe`，且已在 UE 编辑器内配置并连接 Perforce（需明确填写服务器、用户、工作区，不使用 `UseP4Config`）

---

## 安装方式

### 方式一：直接使用预编译包（推荐蓝图项目 / UE 5.6）
1. 前往 [Releases](https://github.com/popoopendoor/UE-P4DependencyCheck/releases) 下载最新版本的预编译压缩包（如 `P4DependencyCheck-UE5.6-Win64-v1.1.0.zip`）。
2. 解压到你的项目 `Plugins/` 目录下，确保路径结构为：
   ```text
   <YourProject>/Plugins/P4DependencyCheck/P4DependencyCheck.uplugin
   ```
3. 启动 Unreal Editor 即可自动启用插件。

### 方式二：从源码编译（C++ 项目或其他 UE5 版本）
1. 将本仓库克隆到项目插件目录：
   ```bash
   git clone https://github.com/popoopendoor/UE-P4DependencyCheck.git Plugins/P4DependencyCheck
   ```
2. 右键 `.uproject` 重新生成工程文件并编译，或使用 UE 自带的 `RunUAT BuildPlugin` 编译：
   ```powershell
   & "<UE_DIR>\Engine\Build\BatchFiles\RunUAT.bat" BuildPlugin `
     -Plugin="<ProjectDir>\Plugins\P4DependencyCheck\P4DependencyCheck.uplugin" `
     -Package="<OutputDir>" -TargetPlatforms=Win64 -Rocket
   ```

---

## 使用方法

1. 在 UE **内容浏览器（Content Browser）** 中选中一个或多个资源。
2. 右键选择 **「P4 依赖检查」**。
3. 在弹出的检查窗口中：
   - 若存在 **未保存资源**，可先点击底部「保存未保存资源」统一保存。
   - 在顶部选择已有的 **目标变更单**，或输入描述回车新建一个变更单。
   - 点击「全选可移入」或按需勾选依赖项，点击右下角 **「移入 #CL」** 确认即可将文件加入目标变更单（不会提交）。
   - 若存在 **重定向器**，可单独勾选后点击「预览并修复重定向器」进行清理。

---

## 许可证

本项目采用 [MIT License](LICENSE) 开源。
