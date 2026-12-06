/**
 ******************************************************************************
 * @file    main.c
 * @brief   极简化重构版本 —— FreeRTOS 空骨架
 *
 * [变更说明 2026-12-06 极简化重构]
 * 1. 原版本在此处调用 systemInit() 并创建 radiolink/usblink/atkp/configParam/
 *    pm/sensors/stabilizer/expModuleMgt 共 9 个业务任务；相关业务代码
 *    （COMMON/COMMUNICATE/CONFIG/EXP_MODULES/FLIGHT/HARDWARE/SYSTEM/USB/
 *    VL53L1X/DSP_Lib）已随极简化重构整体删除，故上述初始化与任务创建一并移除。
 * 2. 本版本仅保留 FreeRTOS 调度器最小启动骨架：创建一个空转任务并启动调度器，
 *    作为后续重构逐步填回业务模块的工程地基。
 * 3. 本文件保持 GBK 编码，与工程内其余源文件一致。
 ******************************************************************************
 */

#include "FreeRTOS.h"   /* FreeRTOS 内核核心头文件（依赖 USER/FreeRTOSConfig.h） */
#include "task.h"       /* 任务管理 API：xTaskCreate / vTaskDelay 等 */

/* 启动任务句柄：极简骨架中仅作占位保留，供后续重构扩展使用 */
TaskHandle_t startTaskHandle;

static void startTask(void *arg);   /* 启动任务前置声明 */

/**
 * @brief  程序入口
 * @note   极简骨架：只创建一个启动任务并启动调度器；
 *         调度器正常启动后 main() 不会继续向下执行。
 * @note   芯片级初始化（时钟已在 system_stm32f4xx.c 的 SystemInit 中配置），
 *         外设初始化将由后续重构按需恢复。
 */
int main(void)
{
    /* 创建启动任务：优先级 2，栈深取 FreeRTOS 最小任务栈配置（150 字） */
    xTaskCreate(startTask, "START_TASK", configMINIMAL_STACK_SIZE, NULL, 2, &startTaskHandle);

    /* 启动 FreeRTOS 调度器，此后 CPU 控制权交给内核 */
    vTaskStartScheduler();

    /* 正常情况下永远不会执行到这里；若堆内存不足导致调度器启动失败，
     * 则死循环兜底，便于调试时在此处下断点观察 */
    while (1)
    {
    }
}

/**
 * @brief  启动任务（极简空转骨架）
 * @param  arg : FreeRTOS 传入的任务参数（本骨架中未使用）
 * @note   后续重构时，在此任务中逐步创建/恢复各业务任务。
 */
static void startTask(void *arg)
{
    for (;;)
    {
        /* 每 1000ms 唤醒一次，仅维持任务存活，用于验证调度器运转正常 */
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ======================= [变更注释] 极简化重构 2026-12-06 =======================
 * 以下两个钩子为编译验证（UV4 -b 命令行构建）发现链接缺失后补充：
 * FreeRTOSConfig.h 开启了 configUSE_IDLE_HOOK 与 configUSE_MALLOC_FAILED_HOOK，
 * 原实现分别位于旧版 main.c 的 vApplicationIdleHook 与
 * COMMON/freeRTOSdebug.c 的 vApplicationMallocFailedHook（两者均已随业务
 * 代码删除），故在此补齐最小实现以满足链接。
 * ============================================================================== */

/**
 * @brief  空闲任务钩子（configUSE_IDLE_HOOK = 1 时由 FreeRTOS 空闲任务循环调用）
 * @note   极简骨架暂不做任何事；后续重构若启用看门狗/低功耗，
 *         在此恢复原版的喂狗逻辑（watchdogReset）与 __WFI 低功耗指令。
 */
void vApplicationIdleHook(void)
{
}

/**
 * @brief  堆内存分配失败钩子（configUSE_MALLOC_FAILED_HOOK = 1 时由内核调用）
 * @note   标准兜底做法：死循环停在此处，便于调试器定位堆耗尽的调用现场。
 */
void vApplicationMallocFailedHook(void)
{
    for (;;)
    {
    }
}
