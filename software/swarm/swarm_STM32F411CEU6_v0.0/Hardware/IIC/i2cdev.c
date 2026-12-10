#include <stdint.h>
#include <stdbool.h>
#include "i2cdev.h"
#include "i2c_drv.h"

/**
 ******************************************************************************
 * @文件    i2cdev.c
 * @说明    I2C 设备层（设备访问层）实现
 *          把驱动层的"消息传输"接口封装成面向寄存器的便捷读写 API，
 *          上层传感器驱动（如 mpu.c / ak8963.c）直接调用本层函数
 * @实现    所有读写最终都构造 I2cMessage 后调用
 *          i2cdrvMessageTransfer() 完成实际总线传输
 ******************************************************************************
 */

/**
 * @brief  IIC 器件初始化
 * @param  dev  要初始化的 I2C 驱动实例指针
 * @return 恒返回 true（初始化结果由底层 i2cdrvInit 保证）
 */
int i2cdevInit(I2C_Dev *dev)
{
	i2cdrvInit(dev);

	return true;
}

/**
 * @brief  IIC 读取外设一个字节
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址
 * @param  data        存放读取结果的缓冲区指针
 * @return true = 读取成功，false = 失败
 * @note   内部转发给 i2cdevRead()，长度固定为 1
 */
bool i2cdevReadByte(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t *data)
{
	return i2cdevRead(dev, devAddress, memAddress, 1, data);
}

/**
 * @brief  IIC 读取外设某一个位
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址
 * @param  bitNum      位号（0 - 7）
 * @param  data        存放读取结果的缓冲区指针（目标位保留原位权值）
 * @return true = 读取成功，false = 失败
 * @note   先读整个字节，再用掩码 (1 << bitNum) 摘出目标位；
 *         结果中的目标位保留其原有位权，其余位为 0
 */
bool i2cdevReadBit(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitNum, uint8_t *data)
{
	uint8_t byte;
	bool status;

	status = i2cdevRead(dev, devAddress, memAddress, 1, &byte);
	*data = byte & (1 << bitNum);   // 掩码摘位：保留目标位，其余位清 0

	return status;
}

/**
 * @brief  IIC 读取外设多个位（位段）
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址
 * @param  bitStart    位段最高位的位置（0 - 7）
 * @param  length      位段长度（1 - 8）
 * @param  data        存放读取结果的缓冲区指针（结果右移到位段最低位对齐）
 * @return true = 读取成功，false = 失败
 * @note   例：bitStart=6、length=3 表示读取寄存器的 [6:4] 位段，
 *         返回值已右移，读出的位段位于结果字节的低位
 */
bool i2cdevReadBits(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitStart, uint8_t length, uint8_t *data)
{
	bool status;
	uint8_t byte;

	if ((status = i2cdevReadByte(dev, devAddress, memAddress, &byte)) == true)
	{
		// 构造位段掩码：((1<<length)-1) 生成 length 个 1，再左移到
		// [bitStart-length+1, bitStart] 的位置，恰好框住目标位段
		uint8_t mask = ((1 << length) - 1) << (bitStart - length + 1);
		byte &= mask;                        // 只保留目标位段，其余位清 0
		byte >>= (bitStart - length + 1);    // 右移，把目标位段对齐到字节低位
		*data = byte;
	}
	return status;
}
/**
 * @brief  IIC 读取外设多个字节
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址（从该地址起连续读取）
 * @param  len         要读取的字节数
 * @param  data        存放读取结果的缓冲区指针
 * @return true = 读取成功，false = 失败
 * @note   构造"带内部地址的读消息"后交给驱动层传输；
 *         原先支持无内部地址的分支已被注释停用
 */
bool i2cdevRead(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint16_t len, uint8_t *data)
{
	I2cMessage message;

//	if (memAddress == I2CDEV_NO_MEM_ADDR)
//	{
//		i2cdrvCreateMessage(&message, devAddress, i2cRead, len, data);
//	}
//	else
	{
		i2cdrvCreateMessageIntAddr(&message, devAddress, false, memAddress, i2cRead, len, data);
	}

	return i2cdrvMessageTransfer(dev, &message);
}
/**
 * @brief  IIC 读取外设 16 位寄存器（内存）地址
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  16 位器件内部寄存器地址
 * @param  len         要读取的字节数
 * @param  data        存放读取结果的缓冲区指针
 * @return true = 读取成功，false = 失败
 * @note   适用于内部地址为 16 位的器件（如 EEPROM / 部分存储器）
 */
bool i2cdevRead16(I2C_Dev *dev, uint8_t devAddress, uint16_t memAddress, uint16_t len, uint8_t *data)
{
	I2cMessage message;

	i2cdrvCreateMessageIntAddr(&message, devAddress, true, memAddress, i2cRead, len, data);

	return i2cdrvMessageTransfer(dev, &message);
}
/**
 * @brief  IIC 写入外设一个字节
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址
 * @param  data        要写入的字节值
 * @return true = 写入成功，false = 失败
 * @note   内部转发给 i2cdevWrite()，长度固定为 1
 */
bool i2cdevWriteByte(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t data)
{
	return i2cdevWrite(dev, devAddress, memAddress, 1, &data);
}
/**
 * @brief  IIC 写入外设某一个位（读-改-写方式）
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址
 * @param  bitNum      位号（0 - 7）
 * @param  data        要写入的位值（非 0 置 1，0 清 0）
 * @return true = 写入成功，false = 失败
 * @note   先读出整个字节，仅修改目标位后回写，
 *         保证同一字节中的其他位不受影响
 */
bool i2cdevWriteBit(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitNum, uint8_t data)
{
    uint8_t byte;
    i2cdevReadByte(dev, devAddress, memAddress, &byte);  // 先读出原字节
    // 按待写值置 1 或清 0 目标位，其余位保持不变
    byte = (data != 0) ? (byte | (1 << bitNum)) : (byte & ~(1 << bitNum));
    return i2cdevWriteByte(dev, devAddress, memAddress, byte);  // 回写整个字节
}
/**
 * @brief  IIC 写入外设多个位（位段，读-改-写方式）
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址
 * @param  bitStart    位段最高位的位置（0 - 7）
 * @param  length      位段长度（1 - 8）
 * @param  data        待写位段值（位于参数字节的低位）
 * @return true = 写入成功，false = 失败
 * @note   先读出原字节，用掩码替换目标位段后回写，
 *         保证位段外的其他位不受影响
 */
bool i2cdevWriteBits(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint8_t bitStart, uint8_t length, uint8_t data)
{
	bool status;
	uint8_t byte;

	if ((status = i2cdevReadByte(dev, devAddress, memAddress, &byte)) == true)
	{
		// 构造位段掩码：框住字节中 [bitStart-length+1, bitStart] 的目标位段
		uint8_t mask = ((1 << length) - 1) << (bitStart - length + 1);
		data <<= (bitStart - length + 1); // shift data into correct position（数据左移到正确位置）
		data &= mask; // zero all non-important bits in data（清除数据中位段以外的无关位）
		byte &= ~(mask); // zero all important bits in existing byte（清除原字节中的目标位段）
		byte |= data; // combine data with existing byte（合并：新位段填入原字节）
		status = i2cdevWriteByte(dev, devAddress, memAddress, byte);  // 回写整个字节
	}

	return status;
}
/**
 * @brief  IIC 写入外设多个字节
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  器件内部寄存器地址（从该地址起连续写入）
 * @param  len         要写入的字节数
 * @param  data        待写数据的缓冲区指针
 * @return true = 写入成功，false = 失败
 * @note   构造"带内部地址的写消息"后交给驱动层传输；
 *         原先支持无内部地址的分支已被注释停用
 */
bool i2cdevWrite(I2C_Dev *dev, uint8_t devAddress, uint8_t memAddress, uint16_t len, uint8_t *data)
{
	I2cMessage message;

//	if (memAddress == I2CDEV_NO_MEM_ADDR)
//	{
//		i2cdrvCreateMessage(&message, devAddress, i2cWrite, len, data);
//	}
//	else
	{
		i2cdrvCreateMessageIntAddr(&message, devAddress, false, memAddress, i2cWrite, len, data);
	}

	return i2cdrvMessageTransfer(dev, &message);
}
/**
 * @brief  IIC 写入外设 16 位寄存器（内存）地址
 * @param  dev         I2C 驱动实例指针
 * @param  devAddress  器件地址
 * @param  memAddress  16 位器件内部寄存器地址
 * @param  len         要写入的字节数
 * @param  data        待写数据的缓冲区指针
 * @return true = 写入成功，false = 失败
 * @note   适用于内部地址为 16 位的器件（如 EEPROM / 部分存储器）
 */
bool i2cdevWrite16(I2C_Dev *dev, uint8_t devAddress, uint16_t memAddress, uint16_t len, uint8_t *data)
{
	I2cMessage message;

	i2cdrvCreateMessageIntAddr(&message, devAddress, true, memAddress, i2cWrite, len, data);

	return i2cdrvMessageTransfer(dev, &message);
}
