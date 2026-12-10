#include <string.h>
#include "stm32f4xx.h"
#include "i2c_drv.h"
#include "config.h"
#include "delay.h"

/*FreeRTOS相关头文件*/
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

/**
 ******************************************************************************
 * @文件    i2c_drv.c
 * @说明    I2C 底层驱动（驱动层）实现
 *          基于 STM32F4 硬件 I2C 外设 + FreeRTOS + DMA 的异步消息传输：
 *          任务层构造 I2cMessage -> 驱动启动传输 -> I2C 事件/错误中断
 *          与 DMA 中断驱动数据搬运 -> 信号量唤醒等待的任务
 * @架构    本文件管理两条独立总线：
 *          sensorsBus（I2C1，传感器总线）与 deckBus（I2C3，扩展板总线），
 *          每条总线由一个 I2cDef 硬件定义表 + I2cDrv 运行时实例描述
 * @时序    写方向：START -> 从机地址(W) -> [内部地址] -> 数据 -> STOP
 *          读方向：START -> 从机地址(W) -> [内部地址] -> 重复 START ->
 *                  从机地址(R) -> DMA 接收数据 -> STOP
 ******************************************************************************
 */

/*==================== 总线速率配置 ====================*/
//传感器IIC总线速度
#define I2C_SENSORS_CLOCK_SPEED	400000
#define I2C_DECK_CLOCK_SPEED	400000

/*==================== 通用常量 ====================*/
// Misc constants.（杂项常量）
#define I2C_NO_BLOCK			0                    // 不阻塞
#define I2C_SLAVE_ADDRESS7      0x30                 // 本机自身的 7 位从机地址（作从机时用）
#define I2C_MAX_RETRIES         2                    // NACK 后的最大重试次数
#define I2C_MESSAGE_TIMEOUT     (1000)               // 等待传输完成的信号量超时（tick 数）

/*==================== 忙等延时参数 ====================*/
// Delay is approx 0.01us per loop @96Mhz
// 96MHz 主频下每圈循环约 0.01us，即每微秒约 10 圈
#define I2CDEV_LOOPS_PER_US  	(10)                 // 每微秒的循环圈数
#define I2CDEV_LOOPS_PER_MS  	(100000)             // 每毫秒的循环圈数
#define I2CDEV_CLK_TS (10 * I2CDEV_LOOPS_PER_US)     // 解锁总线时钟周期的忙等圈数

/*==================== GPIO 电平等待宏（带超时） ====================*/
// 等待引脚变高电平：最多忙等 timeoutcycles 圈，防止死循环
// （也顺带容忍从机的时钟拉伸 clock stretching）
#define GPIO_WAIT_FOR_HIGH(gpio, pin, timeoutcycles)\
{\
	int i = timeoutcycles;\
	while(GPIO_ReadInputDataBit(gpio, pin) == Bit_RESET && i--);\
}

// 等待引脚变低电平：最多忙等 timeoutcycles 圈
#define GPIO_WAIT_FOR_LOW(gpio, pin, timeoutcycles) \
{\
	int i = timeoutcycles;\
	while(GPIO_ReadInputDataBit(gpio, pin) == Bit_SET && i--);\
}


/*==================== 模块内部函数声明 ====================*/
/**
 * IIC底层驱动初始化
 */
static void i2cdrvInitBus(I2cDrv* i2c);
/**
 * IIC DMA初始化
 */
static void i2cdrvDmaSetupBus(I2cDrv* i2c);
/**
 * 启动IIC传输
 */
static void i2cdrvStartTransfer(I2cDrv *i2c);
/**
 * 重启IIC总线
 */
static void i2cdrvTryToRestartBus(I2cDrv* i2c);
/**
 * 环路延时
 */
static inline void i2cdrvRoughLoopDelay(uint32_t us);
/**
 * 解锁IIC总线
 */
static void i2cdrvdevUnlockBus(GPIO_TypeDef* portSCL, GPIO_TypeDef* portSDA, uint16_t pinSCL, uint16_t pinSDA);
/**
 * 清除DMA数据流
 */
static void i2cdrvClearDMA(I2cDrv* i2c);
/**
 * 事件中断服务函数
 */
static void i2cdrvEventIsrHandler(I2cDrv* i2c);
/**
 * 错误中断服务函数
 */
static void i2cdrvErrorIsrHandler(I2cDrv* i2c);
/**
 * DMA中断服务函数
 */
static void i2cdrvDmaIsrHandler(I2cDrv* i2c);

/*==================== 传感器总线（I2C1）硬件定义表 ====================*/
/**
 * 传感器总线定义
 * I2C1：PB8=SCL / PB9=SDA，DMA1_Stream0 接收，挂载 MPU9250 等传感器
 */
static const I2cDef sensorsBusDef =
{
	.i2cPort            = I2C1,                        // I2C 外设：I2C1
	.i2cPerif           = RCC_APB1Periph_I2C1,         // I2C1 外设时钟
	.i2cEVIRQn          = I2C1_EV_IRQn,                // I2C1 事件中断号
	.i2cERIRQn          = I2C1_ER_IRQn,                // I2C1 错误中断号
	.i2cClockSpeed      = I2C_SENSORS_CLOCK_SPEED,     // 总线速率 400kHz
	.gpioSCLPerif       = RCC_AHB1Periph_GPIOB,        // SCL 端口时钟：GPIOB
	.gpioSCLPort        = GPIOB,                       // SCL 引脚端口：GPIOB
	.gpioSCLPin         = GPIO_Pin_8,                  // SCL 引脚：PB8
	.gpioSCLPinSource   = GPIO_PinSource8,             // SCL 引脚源编号：8
	.gpioSDAPerif       = RCC_AHB1Periph_GPIOB,        // SDA 端口时钟：GPIOB
	.gpioSDAPort        = GPIOB,                       // SDA 引脚端口：GPIOB
	.gpioSDAPin         = GPIO_Pin_9,                  // SDA 引脚：PB9
	.gpioSDAPinSource   = GPIO_PinSource9,             // SDA 引脚源编号：9
	.gpioAF             = GPIO_AF_I2C1,                // GPIO 复用功能：I2C1
	.dmaPerif           = RCC_AHB1Periph_DMA1,         // DMA 外设时钟：DMA1
	.dmaChannel         = DMA_Channel_1,               // DMA 通道：通道 1
	.dmaRxStream        = DMA1_Stream0,                // DMA 接收数据流：流 0（I2C1_RX）
	.dmaRxIRQ           = DMA1_Stream0_IRQn,           // DMA 流 0 中断号
	.dmaRxTCFlag        = DMA_FLAG_TCIF0,              // 流 0 传输完成标志
	.dmaRxTEFlag        = DMA_FLAG_TEIF0,              // 流 0 传输错误标志
};

/**
 * 传感器总线驱动实例（对外可见，经 I2C1_DEV 宏引用）
 */
I2cDrv sensorsBus =
{
	.def                = &sensorsBusDef,
};

/*==================== 扩展板总线（I2C3）硬件定义表 ====================*/
/**
 * 扩展板（deck）总线定义
 * I2C3：PA8=SCL / PB4=SDA，DMA1_Stream2 接收，挂载扩展板设备
 */
static const I2cDef deckBusDef =
{
	.i2cPort            = I2C3,                        // I2C 外设：I2C3
	.i2cPerif           = RCC_APB1Periph_I2C3,         // I2C3 外设时钟
	.i2cEVIRQn          = I2C3_EV_IRQn,                // I2C3 事件中断号
	.i2cERIRQn          = I2C3_ER_IRQn,                // I2C3 错误中断号
	.i2cClockSpeed      = I2C_DECK_CLOCK_SPEED,        // 总线速率 400kHz
	.gpioSCLPerif       = RCC_AHB1Periph_GPIOA,        // SCL 端口时钟：GPIOA
	.gpioSCLPort        = GPIOA,                       // SCL 引脚端口：GPIOA
	.gpioSCLPin         = GPIO_Pin_8,                  // SCL 引脚：PA8
	.gpioSCLPinSource   = GPIO_PinSource8,             // SCL 引脚源编号：8
	.gpioSDAPerif       = RCC_AHB1Periph_GPIOB,        // SDA 端口时钟：GPIOB
	.gpioSDAPort        = GPIOB,                       // SDA 引脚端口：GPIOB
	.gpioSDAPin         = GPIO_Pin_4,                  // SDA 引脚：PB4
	.gpioSDAPinSource   = GPIO_PinSource4,             // SDA 引脚源编号：4
	.gpioAF             = GPIO_AF_I2C3,                // GPIO 复用功能：I2C3
	.dmaPerif           = RCC_AHB1Periph_DMA1,         // DMA 外设时钟：DMA1
	.dmaChannel         = DMA_Channel_3,               // DMA 通道：通道 3
	.dmaRxStream        = DMA1_Stream2,                // DMA 接收数据流：流 2（I2C3_RX）
	.dmaRxIRQ           = DMA1_Stream2_IRQn,           // DMA 流 2 中断号
	.dmaRxTCFlag        = DMA_FLAG_TCIF2,              // 流 2 传输完成标志
	.dmaRxTEFlag        = DMA_FLAG_TEIF2,              // 流 2 传输错误标志
};

/**
 * 扩展板总线驱动实例（对外可见，经 I2C3_DEV 宏引用）
 */
I2cDrv deckBus =
{
	.def                = &deckBusDef,
};

/**
 * @brief  环路延时（粗略的软件忙等延时）
 * @param  us  延时微秒数
 * @note   96MHz 主频下每圈约 0.01us，用 volatile 防止编译器优化掉空循环
 */
static inline void i2cdrvRoughLoopDelay(uint32_t us)
{
	volatile uint32_t delay = 0;
//	delay_us(us);
	for(delay = 0; delay < I2CDEV_LOOPS_PER_US * us; ++delay) { };
}
/**
 * @brief  启动 IIC 传输
 * @param  i2c  I2C 驱动实例指针（txMessage 已就绪）
 * @note   读方向先配置并启动 DMA 接收；
 *         之后统一使能事件中断、置 START 位发出起始条件，
 *         后续流程全部由事件中断状态机接管
 */
static void i2cdrvStartTransfer(I2cDrv *i2c)
{
	// 读方向：配置 DMA 接收（目标缓冲区与长度）并启动数据流
	if (i2c->txMessage.direction == i2cRead)
	{
		i2c->DMAStruct.DMA_BufferSize = i2c->txMessage.messageLength;              // 本次接收的字节数
		i2c->DMAStruct.DMA_Memory0BaseAddr = (uint32_t)i2c->txMessage.buffer;      // 接收缓冲区内存地址
		DMA_Init(i2c->def->dmaRxStream, &i2c->DMAStruct);                          // 应用 DMA 配置
		DMA_Cmd(i2c->def->dmaRxStream, ENABLE);                                    // 启动 DMA 数据流
	}

	// 关闭发送缓冲中断，只保留事件中断；写 START 位发起起始条件（保持 PE 外设使能）
	I2C_ITConfig(i2c->def->i2cPort, I2C_IT_BUF, DISABLE);
	I2C_ITConfig(i2c->def->i2cPort, I2C_IT_EVT, ENABLE);
	i2c->def->i2cPort->CR1 = (I2C_CR1_START | I2C_CR1_PE);
}

/**
 * @brief  结束当前消息传输
 * @note   发出 STOP 停止条件并关闭 I2C 中断，释放总线
 */
static void i2cTryNextMessage(I2cDrv* i2c)
{
	i2c->def->i2cPort->CR1 = (I2C_CR1_STOP | I2C_CR1_PE);                            // 发出停止条件
	I2C_ITConfig(i2c->def->i2cPort, I2C_IT_EVT | I2C_IT_BUF, DISABLE);               // 关闭事件与缓冲中断
}

/**
 * @brief  通知客户端任务：当前消息传输已结束
 * @note   在中断上下文中释放"总线空闲"信号量唤醒等待任务；
 *         若唤醒了更高优先级任务，退出中断后立即执行任务切换
 */
static void i2cNotifyClient(I2cDrv* i2c)
{
	portBASE_TYPE xHigherPriorityTaskWoken = pdFALSE;
	xSemaphoreGiveFromISR(i2c->isBusFreeSemaphore, &xHigherPriorityTaskWoken);       // 中断安全地释放信号量
	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);                                    // 需要时在退出中断后切换任务
}
/**
 * @brief  重启 IIC 总线
 * @note   传输超时等异常场景下整条总线重新初始化以恢复
 */
static void i2cdrvTryToRestartBus(I2cDrv* i2c)
{
	i2cdrvInitBus(i2c);
}
/**
 * @brief  IIC DMA 初始化
 * @param  i2c  I2C 驱动实例指针
 * @note   配置 DMA 数据流：外设地址固定为 I2C 数据寄存器 DR，
 *         内存地址自增、字节宽度、普通模式（非循环）、高优先级；
 *         并配置 DMA 数据流中断的 NVIC 优先级
 *         （具体的内存地址与长度在每次读传输前由 i2cdrvStartTransfer 填入）
 */
static void i2cdrvDmaSetupBus(I2cDrv* i2c)
{
	NVIC_InitTypeDef NVIC_InitStructure;

	// 使能 DMA 外设时钟
	RCC_AHB1PeriphClockCmd(i2c->def->dmaPerif, ENABLE);

	// RX DMA Channel Config（DMA 接收通道配置）
	i2c->DMAStruct.DMA_Channel = i2c->def->dmaChannel;                               // DMA 通道
	i2c->DMAStruct.DMA_PeripheralBaseAddr = (uint32_t)&i2c->def->i2cPort->DR;        // 外设地址：I2C 数据寄存器 DR
	i2c->DMAStruct.DMA_Memory0BaseAddr = 0;                                          // 内存地址：传输时再填
	i2c->DMAStruct.DMA_DIR = DMA_DIR_PeripheralToMemory;                             // 方向：外设 -> 内存（接收）
	i2c->DMAStruct.DMA_BufferSize = 0;                                               // 传输长度：传输时再填
	i2c->DMAStruct.DMA_PeripheralInc = DMA_PeripheralInc_Disable;                    // 外设地址固定（始终读写 DR）
	i2c->DMAStruct.DMA_MemoryInc = DMA_MemoryInc_Enable;                             // 内存地址自增
	i2c->DMAStruct.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;             // 外设数据宽度：字节
	i2c->DMAStruct.DMA_MemoryDataSize = DMA_MemoryDataSize_Byte;                     // 内存数据宽度：字节
	i2c->DMAStruct.DMA_Mode = DMA_Mode_Normal;                                       // 普通模式（非循环）
	i2c->DMAStruct.DMA_Priority = DMA_Priority_High;                                 // DMA 优先级：高
	i2c->DMAStruct.DMA_FIFOMode = DMA_FIFOMode_Disable;                              // 直连模式（不用 FIFO）
	i2c->DMAStruct.DMA_FIFOThreshold = DMA_FIFOThreshold_1QuarterFull;               // FIFO 阈值（直连模式下无效）
	i2c->DMAStruct.DMA_MemoryBurst = DMA_MemoryBurst_Single;                         // 内存单次传输（非突发）
	i2c->DMAStruct.DMA_PeripheralBurst = DMA_PeripheralBurst_Single;                 // 外设单次传输（非突发）

	// 配置 DMA 数据流中断的 NVIC 优先级（抢占优先级 6，高于 I2C 中断的 7）
	NVIC_InitStructure.NVIC_IRQChannel = i2c->def->dmaRxIRQ;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 6;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
}
/**
 * @brief  IIC 底层驱动初始化（单条总线）
 * @param  i2c  I2C 驱动实例指针
 * @note   流程：使能时钟 -> GPIO 配置为开漏输出并解锁总线 ->
 *         重新配置为复用功能 -> I2C 外设配置（400kHz 主模式、7 位地址）->
 *         使能错误中断并配置 NVIC -> DMA 初始化 -> 创建信号量与互斥量
 * @note   总线解锁（i2cdrvdevUnlockBus）用于把被从机拉死的
 *         SDA 线通过手动产生时钟脉冲恢复
 */
static void i2cdrvInitBus(I2cDrv* i2c)
{
	I2C_InitTypeDef  I2C_InitStructure;
	NVIC_InitTypeDef NVIC_InitStructure;
	GPIO_InitTypeDef GPIO_InitStructure;

	// Enable GPIOA clock（使能 SDA/SCL 所在 GPIO 端口时钟）
	RCC_AHB1PeriphClockCmd(i2c->def->gpioSDAPerif, ENABLE);
	RCC_AHB1PeriphClockCmd(i2c->def->gpioSCLPerif, ENABLE);
	// Enable I2C_SENSORS clock（使能 I2C 外设时钟）
	RCC_APB1PeriphClockCmd(i2c->def->i2cPerif, ENABLE);

	// Configure I2C_SENSORS pins to unlock bus.
	// 先把 SCL/SDA 配置为普通开漏输出，便于软件控制解锁总线
	GPIO_StructInit(&GPIO_InitStructure);
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_OUT;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_InitStructure.GPIO_OType = GPIO_OType_OD;          // 开漏输出，与 I2C 电气特性一致
	GPIO_InitStructure.GPIO_Pin = i2c->def->gpioSCLPin; // SCL
	GPIO_Init(i2c->def->gpioSCLPort, &GPIO_InitStructure);
	GPIO_InitStructure.GPIO_Pin =  i2c->def->gpioSDAPin; // SDA
	GPIO_Init(i2c->def->gpioSDAPort, &GPIO_InitStructure);

	// 手动产生时钟脉冲，解锁被从机拉低卡死的总线
	i2cdrvdevUnlockBus(i2c->def->gpioSCLPort, i2c->def->gpioSDAPort, i2c->def->gpioSCLPin, i2c->def->gpioSDAPin);

	// Configure I2C_SENSORS pins for AF.
	// 解锁完成后把 SCL/SDA 重新配置为复用功能模式（交由 I2C 外设控制）
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF;
	GPIO_InitStructure.GPIO_Pin = i2c->def->gpioSCLPin; // SCL
	GPIO_Init(i2c->def->gpioSCLPort, &GPIO_InitStructure);
	GPIO_InitStructure.GPIO_Pin =  i2c->def->gpioSDAPin; // SDA
	GPIO_Init(i2c->def->gpioSDAPort, &GPIO_InitStructure);

	//Map gpios to alternate functions（把 GPIO 引脚映射到 I2C 复用功能）
	GPIO_PinAFConfig(i2c->def->gpioSCLPort, i2c->def->gpioSCLPinSource, i2c->def->gpioAF);
	GPIO_PinAFConfig(i2c->def->gpioSDAPort, i2c->def->gpioSDAPinSource, i2c->def->gpioAF);

	// I2C_SENSORS configuration（I2C 外设参数配置）
	I2C_DeInit(i2c->def->i2cPort);                           // 先复位外设到默认状态
	I2C_InitStructure.I2C_Mode = I2C_Mode_I2C;               // 标准 I2C 模式
	I2C_InitStructure.I2C_DutyCycle = I2C_DutyCycle_2;       // 快速模式占空比 2:1
	I2C_InitStructure.I2C_OwnAddress1 = I2C_SLAVE_ADDRESS7;  // 本机自身的 7 位从机地址
	I2C_InitStructure.I2C_Ack = I2C_Ack_Enable;              // 使能应答
	I2C_InitStructure.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;  // 7 位地址模式
	I2C_InitStructure.I2C_ClockSpeed = i2c->def->i2cClockSpeed;  // 总线速率（400kHz）
	I2C_Init(i2c->def->i2cPort, &I2C_InitStructure);

	// Enable I2C_SENSORS error interrupts（使能 I2C 错误中断）
	I2C_ITConfig(i2c->def->i2cPort, I2C_IT_ERR, ENABLE);

	// 配置事件中断与错误中断的 NVIC 优先级（抢占优先级 7，低于 DMA 中断的 6）
	NVIC_InitStructure.NVIC_IRQChannel = i2c->def->i2cEVIRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 7;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 0;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
	NVIC_InitStructure.NVIC_IRQChannel = i2c->def->i2cERIRQn;
	NVIC_Init(&NVIC_InitStructure);

	i2cdrvDmaSetupBus(i2c);                                  // 初始化 DMA 接收数据流

	// 创建总线空闲信号量（任务用它等待传输完成）与总线互斥量（保护消息与总线占用）
	i2c->isBusFreeSemaphore = xSemaphoreCreateBinary();
	i2c->isBusFreeMutex = xSemaphoreCreateMutex();
}
/**
 * @brief  解锁 IIC 总线
 * @param  portSCL  SCL 引脚所在端口
 * @param  portSDA  SDA 引脚所在端口
 * @param  pinSCL   SCL 引脚号
 * @param  pinSDA   SDA 引脚号
 * @note   若从机在传输中途被复位，可能把 SDA 线拉低卡死总线。
 *         处理方法：SCL/SDA 均已配置为 GPIO 开漏输出，
 *         手动产生最多 9 个时钟脉冲，让从机移完卡住的位释放 SDA，
 *         然后再产生一次起始+停止条件使总线回到空闲状态
 */
static void i2cdrvdevUnlockBus(GPIO_TypeDef* portSCL, GPIO_TypeDef* portSDA, uint16_t pinSCL, uint16_t pinSDA)
{
	GPIO_SetBits(portSDA, pinSDA);
	/* Check SDA line to determine if slave is asserting bus and clock out if so */
	/* 检测 SDA 线：若从机仍占用总线（SDA 被拉低），则手动输出时钟脉冲把它"挤"出来 */
	while(GPIO_ReadInputDataBit(portSDA, pinSDA) == Bit_RESET)
	{
		/* Set clock high（时钟拉高） */
		GPIO_SetBits(portSCL, pinSCL);
		/* Wait for any clock stretching to finish. */
		/* 等待从机时钟拉伸（clock stretching）结束，防止脉冲过快 */
		GPIO_WAIT_FOR_HIGH(portSCL, pinSCL, I2CDEV_LOOPS_PER_MS);
		i2cdrvRoughLoopDelay(I2CDEV_CLK_TS);

		/* Generate a clock cycle（产生一个完整的时钟脉冲：低-高） */
		GPIO_ResetBits(portSCL, pinSCL);
		i2cdrvRoughLoopDelay(I2CDEV_CLK_TS);
		GPIO_SetBits(portSCL, pinSCL);
		i2cdrvRoughLoopDelay(I2CDEV_CLK_TS);
	}

	/* Generate a start then stop condition */
	/* SDA 释放后，产生一次"起始 + 停止"条件使总线回到空闲状态 */
	GPIO_SetBits(portSCL, pinSCL);
	i2cdrvRoughLoopDelay(I2CDEV_CLK_TS);
	GPIO_ResetBits(portSDA, pinSDA);
	i2cdrvRoughLoopDelay(I2CDEV_CLK_TS);
	GPIO_ResetBits(portSDA, pinSDA);
	i2cdrvRoughLoopDelay(I2CDEV_CLK_TS);

	/* Set data and clock high and wait for any clock stretching to finish. */
	/* 数据与时钟全部拉高，等待时钟拉伸结束、总线彻底空闲 */
	GPIO_SetBits(portSDA, pinSDA);
	GPIO_SetBits(portSCL, pinSCL);
	GPIO_WAIT_FOR_HIGH(portSCL, pinSCL, I2CDEV_LOOPS_PER_MS);
	/* Wait for data to be high */
	/* 等待 SDA 数据线变高 */
	GPIO_WAIT_FOR_HIGH(portSDA, pinSDA, I2CDEV_LOOPS_PER_MS);
}

//-----------------------------------------------------------
/**
 * @brief  IIC 外设初始化（对外接口）
 * @param  i2c  I2C 驱动实例指针
 * @note   上层 i2cdevInit 调用，实际工作由 i2cdrvInitBus 完成
 */
void i2cdrvInit(I2cDrv* i2c)
{
	i2cdrvInitBus(i2c);
}

/**
 * @brief  创建一个传输信息（不带内部寄存器地址）
 * @param  message       待填充的消息结构体指针
 * @param  slaveAddress  从机地址
 * @param  direction     传输方向（i2cWrite / i2cRead）
 * @param  length        数据字节数
 * @param  buffer        数据缓冲区指针
 * @note   internalAddress 置为无效值，状态初始化为 ACK，
 *         重试次数初始化为 I2C_MAX_RETRIES
 */
void i2cdrvCreateMessage(I2cMessage *message,
                      uint8_t  slaveAddress,
                      I2cDirection  direction,
                      uint32_t length,
                      uint8_t  *buffer)
{
	message->slaveAddress = slaveAddress;
	message->direction = direction;
	message->isInternal16bit = false;                                 // 内部地址宽度标志（本接口不使用内部地址）
	message->internalAddress = I2C_NO_INTERNAL_ADDRESS;               // 无内部地址
	message->messageLength = length;
	message->status = i2cAck;
	message->buffer = buffer;
	message->nbrOfRetries = I2C_MAX_RETRIES;                          // 默认允许重试 2 次
}

/**
 * @brief  创建一个用于传输内部寄存器的信息
 * @param  message       待填充的消息结构体指针
 * @param  slaveAddress  从机地址
 * @param  IsInternal16  内部地址是否为 16 位（true = 16 位，false = 8 位）
 * @param  intAddress    器件内部寄存器地址
 * @param  direction     传输方向（i2cWrite / i2cRead）
 * @param  length        数据字节数
 * @param  buffer        数据缓冲区指针
 * @note   本工程传感器寄存器均为 8 位地址（IsInternal16 传 false）
 */
void i2cdrvCreateMessageIntAddr(I2cMessage *message,
                             uint8_t  slaveAddress,
                             bool IsInternal16,
                             uint16_t intAddress,
                             I2cDirection  direction,
                             uint32_t length,
                             uint8_t  *buffer)
{
	message->slaveAddress = slaveAddress;
	message->direction = direction;
	message->isInternal16bit = IsInternal16;
	message->internalAddress = intAddress;
	message->messageLength = length;
	message->status = i2cAck;
	message->buffer = buffer;
	message->nbrOfRetries = I2C_MAX_RETRIES;                          // 默认允许重试 2 次
}

/**
 * @brief  发送或者接收IIC信息
 * @param  i2c      I2C 驱动实例指针
 * @param  message  要传输的 I2C 消息（含方向、地址、缓冲区等全部信息）
 * @return true = 传输成功（收到 ACK），false = 失败或超时
 * @note   流程：互斥量保护消息数据 -> 拷贝消息到驱动内部 ->
 *         启动传输（中断状态机接管）-> 信号量阻塞等待完成 ->
 *         按 status 判定结果；等待超时则清理 DMA 并重启总线
 */
bool i2cdrvMessageTransfer(I2cDrv* i2c, I2cMessage* message)
{
	bool status = false;

	xSemaphoreTake(i2c->isBusFreeMutex, portMAX_DELAY); // Protect message data（互斥量保护消息数据）
	//	Copy message（拷贝消息到驱动内部）
	memcpy((char*)&i2c->txMessage, (char*)message, sizeof(I2cMessage));
	//	We can now start the ISR sending this message.
	//	现在可以启动中断服务程序发送这条消息了
	i2cdrvStartTransfer(i2c);
	//	Wait for transaction to be done（阻塞等待传输完成）

	// 等待"总线空闲"信号量（传输完成时由中断释放），带超时保护
	if (xSemaphoreTake(i2c->isBusFreeSemaphore, I2C_MESSAGE_TIMEOUT) == pdTRUE)
	{
		if (i2c->txMessage.status == i2cAck)          // 中断状态机报告收到 ACK
		{
			status = true;
		}
	}
	else
	{
		// 等待超时：总线可能被卡死，清理 DMA 并整条总线重新初始化
		i2cdrvClearDMA(i2c);
		i2cdrvTryToRestartBus(i2c);
	//TODO: If bus is really hanged... fail safe
	}

	xSemaphoreGive(i2c->isBusFreeMutex);              // 释放互斥量
	return status;
}

/**
 * @brief  I2C 事件中断服务函数（核心状态机）
 * @param  i2c  I2C 驱动实例指针
 * @note   按 SR1 状态标志分支处理 5 种事件：
 *         SB（起始条件已发出）-> ADDR（地址匹配）->
 *         BTF（字节传输完成）/ RXNE（收到字节）/ TXE（可发下一字节）。
 *         写方向逐字节中断搬运；读方向 ADDR 阶段切换到 DMA 接收。
 *         注意部分分支（BTF 读方向、RXNE）是 DMA 未启用时的兜底路径
 */
static void i2cdrvEventIsrHandler(I2cDrv* i2c)
{
	uint16_t SR1;
	uint16_t SR2;

	// read the status register first（先读状态寄存器 SR1 获取事件类型）
	SR1 = i2c->def->i2cPort->SR1;

	// Start bit event（EV5：起始条件已发出）
	if (SR1 & I2C_SR1_SB)
	{
		i2c->messageIndex = 0;    // 复位数据字节索引

		// 写方向，或带内部地址的复合读：需先发"从机地址+写"
		// （复合读要先写入内部地址，再重复 START 切为读）
		if(i2c->txMessage.direction == i2cWrite ||
		i2c->txMessage.internalAddress != I2C_NO_INTERNAL_ADDRESS)
		{
			// 以发送方身份发送 7 位从机地址（最低位 0 = 写）
			I2C_Send7bitAddress(i2c->def->i2cPort, i2c->txMessage.slaveAddress << 1, I2C_Direction_Transmitter);
		}
		else
		{
			// 纯读方向：先使能应答，再以接收方身份发送从机地址（最低位 1 = 读）
			I2C_AcknowledgeConfig(i2c->def->i2cPort, ENABLE);
			I2C_Send7bitAddress(i2c->def->i2cPort, i2c->txMessage.slaveAddress << 1, I2C_Direction_Receiver);
		}
	}
	// Address event（EV6：从机地址已发送 / 已匹配）
	else if (SR1 & I2C_SR1_ADDR)
	{
		if(i2c->txMessage.direction == i2cWrite ||
		i2c->txMessage.internalAddress != I2C_NO_INTERNAL_ADDRESS)
		{
			SR2 = i2c->def->i2cPort->SR2;                               // clear ADDR（读 SR2 以清除 ADDR 标志）
			// In write mode transmit is always empty so can send up to two bytes
			// （写模式下发送缓冲始终为空，地址匹配后最多可立即连发两个字节）
			if (i2c->txMessage.internalAddress != I2C_NO_INTERNAL_ADDRESS)
			{
				if (i2c->txMessage.isInternal16bit)
				{
					// 16 位内部地址：先发高字节再发低字节
					I2C_SendData(i2c->def->i2cPort, (i2c->txMessage.internalAddress & 0xFF00) >> 8);
					I2C_SendData(i2c->def->i2cPort, (i2c->txMessage.internalAddress & 0x00FF));
				}
				else
				{
					// 8 位内部地址：只发低字节
					I2C_SendData(i2c->def->i2cPort, (i2c->txMessage.internalAddress & 0x00FF));
				}
				i2c->txMessage.internalAddress = I2C_NO_INTERNAL_ADDRESS;   // 内部地址已发送完毕，标记为无效
			}
			I2C_ITConfig(i2c->def->i2cPort, I2C_IT_BUF, ENABLE);        // allow us to have an EV7（使能缓冲中断，进入逐字节传输）
		}
		else // Reading, start DMA transfer（纯读方向：转入 DMA 接收）
		{
			if(i2c->txMessage.messageLength == 1)
			{
				// 只接收 1 字节：关闭应答，收完该字节硬件自动回 NACK 结束
				I2C_AcknowledgeConfig(i2c->def->i2cPort, DISABLE);
			}
			else
			{
				I2C_DMALastTransferCmd(i2c->def->i2cPort, ENABLE); // No repetitive start（标记下一次 DMA 传输为最后一次）
			}
			// Disable buffer I2C interrupts（关闭 I2C 事件与缓冲中断，数据搬运交给 DMA）
			I2C_ITConfig(i2c->def->i2cPort, I2C_IT_EVT | I2C_IT_BUF, DISABLE);
			// Enable the Transfer Complete interrupt（使能 DMA 传输完成与错误中断）
			DMA_ITConfig(i2c->def->dmaRxStream, DMA_IT_TC | DMA_IT_TE, ENABLE);
			I2C_DMACmd(i2c->def->i2cPort, ENABLE); // Enable before ADDR clear（必须在清 ADDR 标志之前使能 DMA，否则首字节丢失）

			__DMB();                         // Make sure instructions (clear address) are in correct order（内存屏障：确保"清 ADDR"排在 DMA 使能之后执行）
			SR2 = i2c->def->i2cPort->SR2;    // clear ADDR（读 SR2 清除 ADDR 标志，从机开始送出数据）
		}
	}
	// Byte transfer finished（EV8_2：字节传输完成）
	else if (SR1 & I2C_SR1_BTF)
	{
		SR2 = i2c->def->i2cPort->SR2;
		if (SR2 & I2C_SR2_TRA) // In write mode?（当前处于发送状态？）
		{
			if (i2c->txMessage.direction == i2cRead) // internal address read（复合读：内部地址刚发完）
			{
				/* Internal address written, switch to read */
				/* 内部地址已写入，重新发起 START 切换到读方向 */
				i2c->def->i2cPort->CR1 = (I2C_CR1_START | I2C_CR1_PE); // Generate start（产生重复起始条件）
			}
			else
			{
				i2cNotifyClient(i2c);
				// Are there any other messages to transact? If so stop else repeated start.
				// （纯写完成：唤醒任务并发 STOP 结束本次传输）
				i2cTryNextMessage(i2c);
			}
		}
		else // Reading. Shouldn't happen since we use DMA for reading.
		{
			// 读方向不应进入 BTF（正常接收由 DMA 完成），此为兜底路径
			ASSERT(1);
			i2c->txMessage.buffer[i2c->messageIndex++] = I2C_ReceiveData(i2c->def->i2cPort);   // 读走数据寄存器
			if(i2c->messageIndex == i2c->txMessage.messageLength)
			{
				i2cNotifyClient(i2c);
				// Are there any other messages to transact?
				i2cTryNextMessage(i2c);
			}
		}
		// A second BTF interrupt might occur if we don't wait for it to clear.
		// TODO Implement better method.
		// （若不等待 BTF 标志清除，可能再次触发一次 BTF 中断；此处原地等待标志清零）
		while (i2c->def->i2cPort->CR1 & 0x0100) { ; }
	}
	// Byte received（EV7：收到一个字节）
	else if (SR1 & I2C_SR1_RXNE) // Should not happen when we use DMA for reception.
	{
		// 正常接收走 DMA，此分支是未启用 DMA 时的兜底接收路径
		i2c->txMessage.buffer[i2c->messageIndex++] = I2C_ReceiveData(i2c->def->i2cPort);
		if(i2c->messageIndex == i2c->txMessage.messageLength)
		{
			I2C_ITConfig(i2c->def->i2cPort, I2C_IT_BUF, DISABLE);   // disable RXE to get BTF（最后一个字节：关闭缓冲中断，等 BTF 收尾）
		}
	}
	// Byte ready to be transmitted（EV8：发送缓冲空，可写入下一字节）
	else if (SR1 & I2C_SR1_TXE)
	{
		if (i2c->txMessage.direction == i2cRead)
		{
			// Disable TXE to flush and get BTF to switch to read.
			// Switch must be done in BTF or strange things happen.
			// （读方向却触发 TXE：关闭缓冲中断，让发送缓冲排空并等 BTF；
			//   读/写方向的切换必须放在 BTF 分支处理，否则会出现异常）
			I2C_ITConfig(i2c->def->i2cPort, I2C_IT_BUF, DISABLE);
		}
		else
		{
			I2C_SendData(i2c->def->i2cPort, i2c->txMessage.buffer[i2c->messageIndex++]);   // 发送下一个数据字节
			if(i2c->messageIndex == i2c->txMessage.messageLength)
			{
				// Disable TXE to allow the buffer to flush and get BTF
				// （数据全部写入：关闭缓冲中断，等缓冲排空后由 BTF 收尾）
				I2C_ITConfig(i2c->def->i2cPort, I2C_IT_BUF, DISABLE);
			}
		}
	}
}

/**
 * @brief  I2C 错误中断服务函数
 * @param  i2c  I2C 驱动实例指针
 * @note   AF（应答失败，NACK）：还有重试次数则重新发起 START 重试；
 *         重试耗尽则把消息标记为 NACK，唤醒任务并结束传输。
 *         其余错误（总线错误 / 溢出 / 仲裁丢失）仅清除标志继续
 */
static void i2cdrvErrorIsrHandler(I2cDrv* i2c)
{
	if (I2C_GetFlagStatus(i2c->def->i2cPort, I2C_FLAG_AF))        // AF：应答失败（从机无应答）
	{
		if(i2c->txMessage.nbrOfRetries-- > 0)
		{
			// Retry by generating start（还有重试机会：重新发起 START 重试本次传输）
			i2c->def->i2cPort->CR1 = (I2C_CR1_START | I2C_CR1_PE);
		}
		else
		{
			// Failed so notify client and try next message if any.
			// （重试耗尽：标记 NACK，唤醒任务并结束传输）
			i2c->txMessage.status = i2cNack;
			i2cNotifyClient(i2c);
			i2cTryNextMessage(i2c);
		}
		I2C_ClearFlag(i2c->def->i2cPort, I2C_FLAG_AF);            // 清除 AF 标志
	}
	if (I2C_GetFlagStatus(i2c->def->i2cPort, I2C_FLAG_BERR))      // BERR：总线错误（START/STOP 时序非法）
	{
		I2C_ClearFlag(i2c->def->i2cPort, I2C_FLAG_BERR);          // 仅清除标志
	}
	if (I2C_GetFlagStatus(i2c->def->i2cPort, I2C_FLAG_OVR))       // OVR：溢出错误
	{
		I2C_ClearFlag(i2c->def->i2cPort, I2C_FLAG_OVR);           // 仅清除标志
	}
	if (I2C_GetFlagStatus(i2c->def->i2cPort, I2C_FLAG_ARLO))      // ARLO：仲裁丢失错误
	{
		I2C_ClearFlag(i2c->def->i2cPort,I2C_FLAG_ARLO);           // 仅清除标志
	}
}
/**
 * @brief  清除DMA中断标志
 * @param  i2c  I2C 驱动实例指针
 * @note   关闭 DMA 数据流与 I2C 的 DMA 请求，撤销完成/错误中断使能，
 *         供传输超时后的恢复路径（i2cdrvMessageTransfer 超时分支）使用
 */
static void i2cdrvClearDMA(I2cDrv* i2c)
{
	DMA_Cmd(i2c->def->dmaRxStream, DISABLE);                                  // 关闭 DMA 数据流
	DMA_ClearITPendingBit(i2c->def->dmaRxStream, i2c->def->dmaRxTCFlag);      // 清除传输完成中断标志
	I2C_DMACmd(i2c->def->i2cPort, DISABLE);                                   // 关闭 I2C 的 DMA 请求
	I2C_DMALastTransferCmd(i2c->def->i2cPort, DISABLE);                       // 取消"最后一次传输"标记
	DMA_ITConfig(i2c->def->dmaRxStream, DMA_IT_TC | DMA_IT_TE, DISABLE);      // 关闭 DMA 完成/错误中断
}
/**
 * @brief  事件中断服务函数（DMA 数据流中断）
 * @param  i2c  I2C 驱动实例指针
 * @note   TC（接收完成）：清理 DMA、唤醒任务、发 STOP 结束传输；
 *         TE（传输错误）：清标志、标记 NACK、唤醒任务并结束传输
 */
static void i2cdrvDmaIsrHandler(I2cDrv* i2c)
{
	if (DMA_GetFlagStatus(i2c->def->dmaRxStream, i2c->def->dmaRxTCFlag)) // Tranasfer complete（DMA 接收完成）
	{
		i2cdrvClearDMA(i2c);                 // 清理 DMA 配置
		i2cNotifyClient(i2c);                // 唤醒等待传输结果的任务
		// Are there any other messages to transact?
		i2cTryNextMessage(i2c);              // 发 STOP 条件结束本次传输
	}
	if (DMA_GetFlagStatus(i2c->def->dmaRxStream, i2c->def->dmaRxTEFlag)) // Transfer error（DMA 传输错误）
	{
		DMA_ClearITPendingBit(i2c->def->dmaRxStream, i2c->def->dmaRxTEFlag);   // 清除传输错误标志
		//TODO: Best thing we could do?
		i2c->txMessage.status = i2cNack;     // 标记本次传输失败
		i2cNotifyClient(i2c);                // 唤醒等待传输结果的任务
		i2cTryNextMessage(i2c);              // 发 STOP 条件结束本次传输
	}
}


/*==================== 中断向量入口 ====================*/
// 函数名与启动文件的中断向量表严格对应，
// __attribute__((used)) 防止编译器把"无人引用"的 ISR 优化删除

// 传感器总线：I2C1 错误中断入口
void __attribute__((used)) I2C1_ER_IRQHandler(void)
{
	i2cdrvErrorIsrHandler(&sensorsBus);
}

// 传感器总线：I2C1 事件中断入口
void __attribute__((used)) I2C1_EV_IRQHandler(void)
{
	i2cdrvEventIsrHandler(&sensorsBus);
}

// 传感器总线：DMA1 数据流 0 接收中断入口
void __attribute__((used)) DMA1_Stream0_IRQHandler(void)
{
	i2cdrvDmaIsrHandler(&sensorsBus);
}

// 扩展板总线：I2C3 错误中断入口
void __attribute__((used)) I2C3_ER_IRQHandler(void)
{
	i2cdrvErrorIsrHandler(&deckBus);
}

// 扩展板总线：I2C3 事件中断入口
void __attribute__((used)) I2C3_EV_IRQHandler(void)
{
	i2cdrvEventIsrHandler(&deckBus);
}

// 扩展板总线：DMA1 数据流 2 接收中断入口
void __attribute__((used)) DMA1_Stream2_IRQHandler(void)
{
	i2cdrvDmaIsrHandler(&deckBus);
}
