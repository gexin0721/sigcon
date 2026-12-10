#ifndef __I2C_H
#define __I2C_H
#include "stm32f4xx.h"
/*FreeRTOS相关头文件*/
#include "FreeRTOS.h"
#include "semphr.h"
#include "queue.h"

// 内部地址无效值：当消息的 internalAddress 为此值时，
// 表示本次传输不携带内部寄存器地址（纯数据读写）
#define I2C_NO_INTERNAL_ADDRESS   0xFFFF

/**
 ******************************************************************************
 * @文件    i2c_drv.h
 * @说明    I2C 底层驱动（驱动层）接口定义
 *          基于 STM32F4 硬件 I2C 外设 + FreeRTOS 中断 + DMA 实现，
 *          消息通过队列交给 I2C 中断服务程序异步处理，
 *          上层用信号量等待传输完成
 * @分层    i2cdev.c（设备层，面向寄存器读写）--> i2c_drv.c（驱动层，
 *          面向总线传输）--> STM32 硬件外设
 ******************************************************************************
 */

// I2C 传输状态枚举：从机应答情况
typedef enum
{
	i2cAck,     // 从机已应答（ACK，传输成功）
	i2cNack     // 从机未应答（NACK，传输失败）
} I2cStatus;

// I2C 传输方向枚举
typedef enum
{
	i2cWrite,   // 写方向（主机 -> 从机）
	i2cRead     // 读方向（从机 -> 主机）
} I2cDirection;

/**
 * I2C 传输消息结构体：承载一次完整 I2C 事务的全部信息，
 * 该结构体会被提交给 I2C 中断服务程序（ISR）排队处理
 */
typedef struct _I2cMessage
{
	uint32_t         messageLength;		  //< 本次要发送或接收的数据字节数
	uint8_t          slaveAddress;		  //  I2C 总线上从机器件的地址
	uint8_t          nbrOfRetries;      //< 传输失败（NACK）后的重试次数
	I2cDirection     direction;         //< 传输方向（i2cWrite / i2cRead）
	I2cStatus        status;            //  I2C 传输状态（i2cAck / i2cNack）
	xQueueHandle     clientQueue;       //  接收数据后投递目标队列（本工程未使用）
	bool             isInternal16bit;   //< 内部寄存器地址是否为 16 位（false 则为 8 位）
	uint16_t         internalAddress;   //  器件内部寄存器（存储）地址
	uint8_t          *buffer;           //  数据缓冲区指针：发送时从此处取数，接收时写入此处
} I2cMessage;

/**
 * I2C 硬件定义结构体：描述一条 I2C 总线所需的全部硬件资源，
 * 每条总线在 c 文件中以 const 实例给出（sensorsBusDef / deckBusDef）
 */
typedef struct
{
	I2C_TypeDef*        i2cPort;             // I2C 外设寄存器基址（I2C1 / I2C3）
	uint32_t            i2cPerif;            // I2C 外设时钟（RCC 定义）
	uint32_t            i2cEVIRQn;           // I2C 事件中断号
	uint32_t            i2cERIRQn;           // I2C 错误中断号
	uint32_t            i2cClockSpeed;       // I2C 总线时钟速率（Hz，如 400kHz）
	uint32_t            gpioSCLPerif;        // SCL 引脚所在 GPIO 端口时钟
	GPIO_TypeDef*       gpioSCLPort;         // SCL 引脚 GPIO 端口
	uint32_t            gpioSCLPin;          // SCL 引脚号
	uint32_t            gpioSCLPinSource;    // SCL 引脚源编号（复用映射用）
	uint32_t            gpioSDAPerif;        // SDA 引脚所在 GPIO 端口时钟
	GPIO_TypeDef*       gpioSDAPort;         // SDA 引脚 GPIO 端口
	uint32_t            gpioSDAPin;          // SDA 引脚号
	uint32_t            gpioSDAPinSource;    // SDA 引脚源编号（复用映射用）
	uint32_t            gpioAF;              // GPIO 复用功能编号（GPIO_AF_I2Cx）
	uint32_t            dmaPerif;            // DMA 外设时钟
	uint32_t            dmaChannel;          // DMA 通道号
	DMA_Stream_TypeDef* dmaRxStream;         // DMA 接收数据流
	uint32_t            dmaRxIRQ;            // DMA 接收数据流中断号
	uint32_t            dmaRxTCFlag;         // DMA 传输完成标志
	uint32_t            dmaRxTEFlag;         // DMA 传输错误标志

} I2cDef;

/**
 * I2C 驱动实例结构体：一条总线的运行时状态，
 * 硬件定义（def）+ 传输中间状态 + FreeRTOS 同步对象
 */
typedef struct
{
	const I2cDef *def;                    //< 指向该总线的硬件定义（I2cDef 常量表）
	I2cMessage txMessage;                 //< 当前正在传输的 I2C 消息（驱动内部拷贝）
	uint32_t messageIndex;                //< 已发送 / 已接收的字节索引
	uint32_t nbrOfretries;                //< 已重试次数
	SemaphoreHandle_t isBusFreeSemaphore; //< 总线空闲信号量：任务阻塞等待传输完成
	SemaphoreHandle_t isBusFreeMutex;     //< 总线互斥量：保护消息数据与总线占用
	DMA_InitTypeDef DMAStruct;            //  DMA 配置结构体，传输建立时使用
} I2cDrv;

// 两条 I2C 总线驱动实例的定义在 c 文件中
// 传感器总线（I2C1，PB8=SCL / PB9=SDA，挂载 MPU9250 等传感器）
extern I2cDrv sensorsBus;
// 扩展板总线（I2C3，PA8=SCL / PB4=SDA，挂载 deck 扩展设备）
extern I2cDrv deckBus;
/**
 * @brief  按 I2cDef 静态定义初始化 I2C 外设
 *
 * @param  i2c  I2C 驱动实例指针（内含硬件定义表）
 */
void i2cdrvInit(I2cDrv* i2c);

/**
 * @brief  通过 I2C 总线发送或接收一条消息
 *
 *         消息传输由信号量同步，底层使用中断异步搬运数据。
 *
 * @param  i2c      要使用的 I2C 总线（驱动实例）。
 * @param  message  I2cMessage 结构体，包含本次 I2C 事务的全部信息。
 *                  若发生 NACK，其 status 会被改写。
 * @return          true 表示传输成功，false 表示失败。
 */
bool i2cdrvMessageTransfer(I2cDrv* i2c, I2cMessage* message);


/**
 * @brief  创建一条不带内部寄存器地址的传输消息
 *
 * @param  message       待填充的消息结构体指针。
 * @param  slaveAddress  I2C 从机地址
 * @param  direction     i2cWrite 或 i2cRead
 * @param  length        消息长度（数据字节数）
 * @param  buffer        发送 / 接收数据缓冲区指针
 */
void i2cdrvCreateMessage(I2cMessage *message,
                      uint8_t  slaveAddress,
                      I2cDirection  direction,
                      uint32_t length,
                      uint8_t  *buffer);

/**
 * @brief  创建一条携带内部寄存器地址的传输消息
 *         先写入 1~2 字节内部地址（由 IsInternal16 决定宽度），
 *         随后再写入 / 读取数据（复合传输：写地址 + 读数据）
 *
 * @param  message       待填充的消息结构体指针。
 * @param  slaveAddress  I2C 从机地址
 * @param  IsInternal16  为 true 时内部地址为 16 位，否则为 8 位。
 * @param  direction     i2cWrite 或 i2cRead
 * @param  length        消息长度（数据字节数）
 * @param  buffer        发送 / 接收数据缓冲区指针
 */
void i2cdrvCreateMessageIntAddr(I2cMessage *message,
                             uint8_t  slaveAddress,
                             bool IsInternal16,
                             uint16_t intAddress,
                             I2cDirection  direction,
                             uint32_t length,
                             uint8_t  *buffer);

#endif
