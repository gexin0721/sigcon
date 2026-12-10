#ifndef __I2CDEV_H
#define __I2CDEV_H
#include <stdint.h>
#include <stdbool.h>
#include "i2c_drv.h"

/**
 ******************************************************************************
 * @文件    i2cdev.h
 * @说明    I2C 设备层（设备访问层）接口定义
 *          在驱动层（i2c_drv）之上封装出面向寄存器的便捷读写 API：
 *          整字节 / 单位 / 多位 / 多字节 的读与写，
 *          以及 16 位内部地址的读写变体
 * @分层    传感器驱动（mpu.c / ak8963.c 等）
 *          --> i2cdev.c（设备层，本文件声明的实现）
 *          --> i2c_drv.c（驱动层）--> STM32 硬件外设
 * @备注    内部地址（memAddress）指器件内部的寄存器地址；
 *          若器件不需要内部地址，使用 I2CDEV_NO_MEM_ADDR 占位
 ******************************************************************************
 */

// 内部地址占位值：表示本次访问不携带器件内部寄存器地址
#define I2CDEV_NO_MEM_ADDR  0xFF

// 设备层与驱动层类型的等价别名（当前两层共用 I2cDrv）
typedef I2cDrv    I2C_Dev;
// 两条可用 I2C 总线的快捷宏（对应驱动层定义的 sensorsBus / deckBus）
#define I2C1_DEV  &sensorsBus
#define I2C3_DEV  &deckBus

/**
 * @brief  从 I2C 外设读取多个字节
 * @param  dev         要读取的 I2C 外设（驱动实例）指针
 * @param  devAddress  要读取的器件地址
 * @param  memAddress  要读取的器件内部地址；不需要内部地址时传 I2CDEV_NO_MEM_ADDR
 * @param  len         要读取的字节数
 * @param  data        存放读取数据的缓冲区指针
 *
 * @return true 表示读取成功，false 表示失败。
 */
bool i2cdevRead(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint16_t len, uint8_t *data);

/**
 * @brief  从 I2C 外设读取多个字节（16 位内部寄存器 / 存储地址版本）
 * @param  dev         要读取的 I2C 外设（驱动实例）指针
 * @param  devAddress  要读取的器件地址
 * @param  memAddress  要读取的 16 位内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  len         要读取的字节数
 * @param  data        存放读取数据的缓冲区指针
 *
 * @return true 表示读取成功，false 表示失败。
 */
bool i2cdevRead16(I2C_Dev *dev, uint8_t devAddress, uint16_t memAddress, uint16_t len, uint8_t *data);

/**
 * @brief  I2C 设备初始化函数
 * @param  dev  要初始化的 I2C 外设（驱动实例）指针
 *
 * @return true 表示初始化成功，false 表示失败。
 */
int i2cdevInit(I2C_Dev *dev);

/**
 * @brief  从 I2C 外设读取一个字节
 * @param  dev         要读取的 I2C 外设（驱动实例）指针
 * @param  devAddress  要读取的器件地址
 * @param  memAddress  要读取的器件内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  data        存放读取数据的缓冲区指针
 *
 * @return true 表示读取成功，false 表示失败。
 */
bool i2cdevReadByte(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t *data);

/**
 * @brief  从 I2C 外设读取一个位
 * @param  dev         要读取的 I2C 外设（驱动实例）指针
 * @param  devAddress  要读取的器件地址
 * @param  memAddress  要读取的器件内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  bitNum      要读取的位号（0 - 7）
 * @param  data        存放读取数据的缓冲区指针
 *
 * @return true 表示读取成功，false 表示失败。
 */
bool i2cdevReadBit(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitNum, uint8_t *data);
/**
 * @brief  从 I2C 外设读取最多 8 个位（位段）
 * @param  dev        要读取的 I2C 外设（驱动实例）指针
 * @param  devAddress 要读取的器件地址
 * @param  memAddress 要读取的器件内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  bitStart   起始位号（0 - 7）
 * @param  length     要读取的位数（1 - 8）
 * @param  data       存放读取数据的缓冲区指针
 *
 * @return true 表示读取成功，false 表示失败。
 */
bool i2cdevReadBits(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitStart, uint8_t length, uint8_t *data);

/**
 * @brief  向 I2C 外设写入多个字节
 * @param  dev         要写入的 I2C 外设（驱动实例）指针
 * @param  devAddress  要写入的器件地址
 * @param  memAddress  要写入的器件内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  len         要写入的字节数
 * @param  data        存放待写数据的缓冲区指针
 *
 * @return true 表示写入成功，false 表示失败。
 */
bool i2cdevWrite(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint16_t len, uint8_t *data);

/**
 * @brief  向 I2C 外设写入多个字节（16 位内部寄存器 / 存储地址版本）
 * @param  dev         要写入的 I2C 外设（驱动实例）指针
 * @param  devAddress  要写入的器件地址
 * @param  memAddress  要写入的 16 位内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  len         要写入的字节数
 * @param  data        存放待写数据的缓冲区指针
 *
 * @return true 表示写入成功，false 表示失败。
 */
bool i2cdevWrite16(I2C_Dev *dev, uint8_t devAddress, uint16_t memAddress, uint16_t len, uint8_t *data);

/**
 * @brief  向 I2C 外设写入一个字节
 * @param  dev         要写入的 I2C 外设（驱动实例）指针
 * @param  devAddress  要写入的器件地址
 * @param  memAddress  要写入的器件内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  data        要写入的字节值
 *
 * @return true 表示写入成功，false 表示失败。
 */
bool i2cdevWriteByte(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t data);

/**
 * @brief  向 I2C 外设写入一个位（读-改-写方式）
 * @param  dev         要写入的 I2C 外设（驱动实例）指针
 * @param  devAddress  要写入的器件地址
 * @param  memAddress  要写入的器件内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  bitNum      要写入的位号（0 - 7）
 * @param  data        要写入的位值（非 0 置 1，0 清 0）
 *
 * @return true 表示写入成功，false 表示失败。
 */
bool i2cdevWriteBit(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitNum, uint8_t data);

/**
 * @brief  向 I2C 外设写入最多 8 个位（位段，读-改-写方式）
 * @param  dev        要写入的 I2C 外设（驱动实例）指针
 * @param  devAddress 要写入的器件地址
 * @param  memAddress  要写入的器件内部地址；不需要时传 I2CDEV_NO_MEM_ADDR
 * @param  bitStart   起始位号（0 - 7）
 * @param  length     要写入的位数（1 - 8）
 * @param  data       包含待写位段的字节值
 *
 * @return true 表示写入成功，false 表示失败。
 */
bool i2cdevWriteBits(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitStart, uint8_t length, uint8_t data);

#endif //__I2CDEV_H
