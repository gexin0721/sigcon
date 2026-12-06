# 项目施工手册

> 面向 AI 辅助开发的速查手册。开始工作前先通读本文件。

## 1. 项目概况

- **项目**：swarm 集群原型机（四轴飞行器基底）
- **基底来源**：正点原子 MiniFly 固件（ATK MiniFly）
- **工程路径**：`software/swarm/swarm_stm32f103c8t6_v0.0/`
- **目标芯片**：STM32F411CEU6（Cortex-M4F，512K Flash / 128K RAM，系统时钟 96MHz）
- **RTOS**：FreeRTOS V9.0.0（ARM_CM4F 端口 + heap_4，堆 30KB，见 USER/FreeRTOSConfig.h）

## 2. 目录结构

| 目录/文件 | 内容 |
|---|---|
| `CORE/` | CMSIS 内核头文件 + startup_stm32f411xe.s 启动文件 |
| `FWLIB/` | STM32F4 标准外设库 |
| `FreeRTOS/` | FreeRTOS V9.0.0 内核（含各移植端口，工程仅使用 ARM_CM4F + heap_4） |
| `USER/` | Keil 工程 Firmware_F411.uvprojx、main.c（FreeRTOS 启动骨架）、FreeRTOSConfig.h、stm32f4xx_it.c、system_stm32f4xx.c、BIN/ |
| `OBJ/` | 编译输出（可整体删除，Keil 自动重建） |
| `keilkilll.bat` | 清理 OBJ 编译中间产物 |
| `readme.txt` | 正点原子原版说明（硬件资源表、固件历史，GBK 编码） |

## 3. 编译规则

- **IDE**：Keil MDK；UV4 命令行位于 `D:\Keil_v5\UV4\UV4.exe`
- **命令行编译**：
  ```powershell
  Start-Process "D:\Keil_v5\UV4\UV4.exe" -ArgumentList @("-b","`"<uvprojx 绝对路径>`"","-j0","-o","build_log.txt") -Wait -PassThru
  ```
- **退出码**：`0`=无错误无警告；`1`=有警告；`2`=有错误；`3`=致命
- **编译日志是 GBK 编码**，读取必须用 `[System.Text.Encoding]::GetEncoding("GBK")`
- 产物：`OBJ\Firmware_F411.hex`；AfterMake 步骤自动生成 `USER\BIN\Firmware_F411_V1.3.bin`
- 编译产生大量 OBJ 中间文件（.o/.crf/.d），git status 出现 `??` 属正常现象；可用 `keilkilll.bat` 清理

## 4. 烧录规则

- **调试器**：ATK Mini-CMSIS-DAP（uvoptx 已配置 CMSIS_AGDI.dll）
- **命令行烧录**：
  ```powershell
  Start-Process "D:\Keil_v5\UV4\UV4.exe" -ArgumentList @("-f","`"<uvprojx 绝对路径>`"","-j0","-o","flash_log.txt") -Wait -PassThru
  ```
- **备选**：J-Link 已安装（`C:\Program Files\SEGGER\JLink\JLink.exe`）；STM32CubeProgrammer 未安装（ST-Link 需先安装它，或给 Keil 配置 ST-Link 驱动）
- ⚠️ **固件链接地址 0x08008000**（分区：0x08000000 bootloader 16K → 参数区 16K → 固件区）。**单独烧录固件后复位不会自启动**（复位向量在 0x08000000）。可选方式：
  1. 调试器加载运行（Keil 下载调试，快速看现象）
  2. 烧完整 bootloader + 固件（原版架构）
  3. 把链接地址改回 0x08000000 裸机直烧（改 IROM/OCR_RVCT4 并设置 VTOR）
- 🔒 **烧录是硬件操作：必须先对接、得到用户明确“批准”后执行；执行前先探测调试器在线（Get-PnpDevice 过滤 CMSIS-DAP / ST-Link / J-Link）**

## 5. 编码约定

- 全工程源码为 **GBK 编码 + CRLF 换行**（中文注释）：
  - `main.c`、`FreeRTOSConfig.h`、`readme.txt`、`uvoptx` 等不可直接用常规文本编辑工具修改
  - **修改 GBK 文件的固定流程**：Write 写 UTF-8 临时文件（放 %TEMP%）→ PowerShell 以 UTF-8 读入 → CRLF 归一化 → 以 GBK 写出 → 删除临时文件；PowerShell 命令行内不出现中文字符串
- `uvprojx` 为 UTF-8（XML），可直接编辑
- 新建源码文件一律保持 GBK + CRLF，与工程一致
