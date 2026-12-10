#include "config.h"
#include "stdbool.h"
#include "delay.h"
#include "ak8963.h"

/**
 ******************************************************************************
 * @文件    ak8963.c
 * @说明    AK8963 三轴磁力计驱动实现
 *          通过 i2cdev 通用读写接口访问 AK8963 寄存器，
 *          提供初始化、自检、三轴磁场数据读取等功能
 * @备注    AK8963 寄存器数据为小端序（低字节在前），
 *          拼装 16 位数据时为 (高字节 << 8) | 低字节
 ******************************************************************************
 */

/*---------------- 模块内部静态变量 ----------------*/
static uint8_t devAddr;          // 当前器件 I2C 地址
static u8 buffer[6];             // 寄存器读写缓冲区
static I2C_Dev *I2Cx;            // 当前使用的 I2C 总线设备
static bool isInit;              // 初始化完成标志

static bool ak8963EvaluateSelfTest(s16 min, s16 max, s16 value, char* string);

/**
 * @brief  初始化 AK8963 磁力计
 * @param  i2cPort  I2C 设备指针（指向 I2cDrv 驱动实例）
 * @note   仅记录 I2C 设备与器件地址（MPU9250 内部磁力计固定 0x0C），
 *         已初始化过则直接返回，避免重复配置
 */
void ak8963Init(I2C_Dev *i2cPort)
{
	if (isInit)
		return;

	I2Cx = i2cPort;
	devAddr = AK8963_ADDRESS_00;
}

/**
 * @brief  校验 AK8963 的 I2C 连接
 *         确认器件已连接且应答符合预期
 * @return true  连接有效（WIA 寄存器返回器件 ID 0x48）
 * @return false 连接无效或读取出错
 */
bool ak8963TestConnection()
{
	if (i2cdevReadByte(I2Cx, devAddr, AK8963_RA_WIA, buffer) == 1)
	{
		return (buffer[0] == 0x48);
	}
	return false;
}

/**
 * @brief  AK8963 自检
 *         进入自检模式，利用芯片内部自激磁场源产生测试磁场，
 *         测量 X/Y/Z 三轴数据并与出厂判定上下限比较
 * @return true  三轴自检全部通过
 * @return false 任一轴超出上下限或通信失败
 * @note   自检结束后用保存的原始配置恢复器件工作模式
 */
/*AK8963自检*/
bool ak8963SelfTest(void)
{
	bool testStatus = true;
	s16 mx, my, mz;  // 自检测得的 X/Y/Z 轴磁场值
	u8 confSave;     // 保存进入自检前的 CNTL 配置，自检后恢复
	u8 timeout = 20; // 等待数据就绪的超时计数（单位 ms）

	// 先读出当前 CNTL 配置，自检结束后恢复
	if (i2cdevReadByte(I2Cx, devAddr, AK8963_RA_CNTL, &confSave) == false)
	{
		// TODO: 错误处理
		return false;
	}

	ak8963SetMode(AK8963_MODE_POWERDOWN);                   // 先断电，切换模式前需复位状态
	ak8963SetSelfTest(true);                                // 使能内部自检磁场源
	ak8963SetMode(AK8963_MODE_16BIT | AK8963_MODE_SELFTEST);// 16 位分辨率 + 自检模式
	ak8963GetOverflowStatus();// Clear ST1 by reading ST2（读 ST2 寄存器以清除 ST1 标志）

	// 轮询等待数据就绪（DRDY 置位），最长等待 timeout 毫秒
	while (!ak8963GetDataReady() && timeout--)
	{
		delay_xms(1);
	}
	ak8963GetHeading(&mx, &my, &mz);        // 读取自检测量结果
	ak8963SetMode(AK8963_MODE_POWERDOWN);   // 结束自检，先断电

	// 三轴测量值逐一与判定上下限比较
	if (ak8963EvaluateSelfTest(AK8963_ST_X_MIN, AK8963_ST_X_MAX, mx, "X") &&
		ak8963EvaluateSelfTest(AK8963_ST_Y_MIN, AK8963_ST_Y_MAX, my, "Y") &&
		ak8963EvaluateSelfTest(AK8963_ST_Z_MIN, AK8963_ST_Z_MAX, mz, "Z"))
	{
		printf("AK8963 Self test [OK].\n");
	}else
	{
		printf("AK8963 Self test [FAIL].\n");
		testStatus = false;
	}

	ak8963SetMode(confSave);// Power up with saved config（用保存的配置恢复工作模式）

	return testStatus;
}

/**
 * @brief  自检单轴结果判定
 * @param  min     判定下限
 * @param  max     判定上限
 * @param  value   实际测量值
 * @param  string  轴名字符串（打印用，如 "X" / "Y" / "Z"）
 * @return true  测量值在 [min, max] 区间内
 * @return false 超出区间，打印失败详情
 */
static bool ak8963EvaluateSelfTest(s16 min, s16 max, s16 value, char* string)
{
	if (value < min || value > max)
	{
		printf("Self test %s [FAIL]. low: %d, high: %d, measured: %d\n", string, min, max, value);
		return false;
	}
	return true;
}

/**
 * @brief  读取器件 ID（WIA 寄存器，AK8963 固定返回 0x48）
 */
u8 ak8963GetDeviceID()
{
	i2cdevReadByte(I2Cx, devAddr, AK8963_RA_WIA, buffer);
	return buffer[0];
}

// INFO 寄存器
/**
 * @brief  读取器件信息寄存器（INFO）
 */
u8 ak8963GetInfo()
{
	i2cdevReadByte(I2Cx, devAddr, AK8963_RA_INFO, buffer);
	return buffer[0];
}

// ST1 寄存器
/**
 * @brief  读取数据就绪标志（ST1 寄存器 DRDY 位）
 * @return 1 = 新磁场数据就绪可读，0 = 尚未就绪
 */
u8 ak8963GetDataReady()
{
	i2cdevReadBit(I2Cx, devAddr, AK8963_RA_ST1, AK8963_ST1_DRDY_BIT, buffer);
	return buffer[0];
}

// H* 寄存器
/**
 * @brief  一次性读取 X/Y/Z 三轴磁场数据
 * @param  x  存放 X 轴磁场读数（16 位有符号）
 * @param  y  存放 Y 轴磁场读数
 * @param  z  存放 Z 轴磁场读数
 * @note   连续读取 HXL 起始 6 字节，AK8963 为小端序：
 *         每轴数据为 (高字节 << 8) | 低字节
 */
void ak8963GetHeading(s16 *x, s16 *y, s16 *z)
{
	i2cdevRead(I2Cx, devAddr, AK8963_RA_HXL, 6, buffer);
	*x = (((s16) buffer[1]) << 8) | buffer[0];
	*y = (((s16) buffer[3]) << 8) | buffer[2];
	*z = (((s16) buffer[5]) << 8) | buffer[4];
}
/**
 * @brief  单次触发测量并读取 X 轴磁场数据
 * @return X 轴 16 位有符号读数
 * @note   写 CNTL 为单次测量模式触发一次测量，再读 HXL/HXH
 */
s16 ak8963GetHeadingX()
{
	i2cdevWriteByte(I2Cx, devAddr, AK8963_RA_CNTL, AK8963_MODE_SINGLE);
	i2cdevRead(I2Cx, devAddr, AK8963_RA_HXL, 2, buffer);
	return (((s16) buffer[1]) << 8) | buffer[0];
}
/**
 * @brief  单次触发测量并读取 Y 轴磁场数据
 * @return Y 轴 16 位有符号读数
 */
s16 ak8963GetHeadingY()
{
	i2cdevWriteByte(I2Cx, devAddr, AK8963_RA_CNTL, AK8963_MODE_SINGLE);
	i2cdevRead(I2Cx, devAddr, AK8963_RA_HYL, 2, buffer);
	return (((s16) buffer[1]) << 8) | buffer[0];
}
/**
 * @brief  单次触发测量并读取 Z 轴磁场数据
 * @return Z 轴 16 位有符号读数
 */
s16 ak8963GetHeadingZ()
{
	i2cdevWriteByte(I2Cx, devAddr, AK8963_RA_CNTL, AK8963_MODE_SINGLE);
	i2cdevRead(I2Cx, devAddr, AK8963_RA_HZL, 2, buffer);
	return (((s16) buffer[1]) << 8) | buffer[0];
}

// ST2 寄存器
/**
 * @brief  读取磁力计溢出标志（ST2 寄存器 HOFL 位）
 * @return true = 溢出，本次磁场数据无效需丢弃
 * @note   读取 ST2 会顺带清除 ST1 的数据就绪标志
 */
bool ak8963GetOverflowStatus()
{
	i2cdevReadBit(I2Cx, devAddr, AK8963_RA_ST2, AK8963_ST2_HOFL_BIT, buffer);
	return buffer[0];
}
/**
 * @brief  读取数据错误标志（ST2 寄存器 DERR 位）
 * @return true = 读取出错
 */
bool ak8963GetDataError()
{
	i2cdevReadBit(I2Cx, devAddr, AK8963_RA_ST2, AK8963_ST2_DERR_BIT, buffer);
	return buffer[0];
}

// CNTL 寄存器
/**
 * @brief  读取当前工作模式（CNTL 寄存器）
 */
u8 ak8963GetMode()
{
	i2cdevReadByte(I2Cx, devAddr, AK8963_RA_CNTL, buffer);
	return buffer[0];
}
/**
 * @brief  设置工作模式（写入 CNTL 寄存器）
 * @param  mode  模式值（AK8963_MODE_xxx 宏，可带分辨率位组合）
 * @note   切换模式前建议先进入断电模式再写新模式
 */
void ak8963SetMode(u8 mode)
{
	i2cdevWriteByte(I2Cx, devAddr, AK8963_RA_CNTL, mode);
}
/**
 * @brief  复位 AK8963
 * @note   将 CNTL 寄存器模式字段写为断电模式实现软复位
 */
void ak8963Reset()
{
	i2cdevWriteBits(I2Cx, devAddr, AK8963_RA_CNTL, AK8963_CNTL_MODE_BIT,
					AK8963_CNTL_MODE_LENGTH, AK8963_MODE_POWERDOWN);
}

// ASTC 寄存器
/**
 * @brief  使能/关闭内部自检磁场源（ASTC 寄存器 SELF 位）
 * @param  enabled  true = 使能自检磁场源，false = 关闭
 */
void ak8963SetSelfTest(bool enabled)
{
	i2cdevWriteBit(I2Cx, devAddr, AK8963_RA_ASTC, AK8963_ASTC_SELF_BIT, enabled);
}

// I2CDIS
/**
 * @brief  禁止 AK8963 的 I2C 接口（I2CDIS 寄存器）
 * @note   一旦禁止将无法再通过 I2C 访问器件，除非重新上电，慎用！
 */
void ak8963DisableI2C()
{
	i2cdevWriteBit(I2Cx, devAddr, AK8963_RA_I2CDIS, AK8963_I2CDIS_BIT, true);
}

// ASA* 寄存器
/**
 * @brief  读取 X/Y/Z 三轴灵敏度调整值（ASA* 寄存器）
 * @param  x  存放 X 轴调整值
 * @param  y  存放 Y 轴调整值
 * @param  z  存放 Z 轴调整值
 * @note   需先进入 Fuse ROM 访问模式（AK8963_MODE_FUSEROM）后读取
 */
void ak8963GetAdjustment(s8 *x, s8 *y, s8 *z)
{
	i2cdevRead(I2Cx, devAddr, AK8963_RA_ASAX, 3, buffer);
	*x = buffer[0];
	*y = buffer[1];
	*z = buffer[2];
}
/**
 * @brief  写入 X/Y/Z 三轴灵敏度调整值
 */
void ak8963SetAdjustment(s8 x, s8 y, s8 z)
{
	buffer[0] = x;
	buffer[1] = y;
	buffer[2] = z;
	i2cdevWrite(I2Cx, devAddr, AK8963_RA_ASAX, 3, buffer);
}
/**
 * @brief  读取 X 轴灵敏度调整值（ASAX 寄存器）
 */
u8 ak8963GetAdjustmentX()
{
	i2cdevReadByte(I2Cx, devAddr, AK8963_RA_ASAX, buffer);
	return buffer[0];
}
/**
 * @brief  写入 X 轴灵敏度调整值
 */
void ak8963SetAdjustmentX(u8 x)
{
	i2cdevWriteByte(I2Cx, devAddr, AK8963_RA_ASAX, x);
}
/**
 * @brief  读取 Y 轴灵敏度调整值（ASAY 寄存器）
 */
u8 ak8963GetAdjustmentY()
{
	i2cdevReadByte(I2Cx, devAddr, AK8963_RA_ASAY, buffer);
	return buffer[0];
}
/**
 * @brief  写入 Y 轴灵敏度调整值
 */
void ak8963SetAdjustmentY(u8 y)
{
	i2cdevWriteByte(I2Cx, devAddr, AK8963_RA_ASAY, y);
}
/**
 * @brief  读取 Z 轴灵敏度调整值（ASAZ 寄存器）
 */
u8 ak8963GetAdjustmentZ()
{
	i2cdevReadByte(I2Cx, devAddr, AK8963_RA_ASAZ, buffer);
	return buffer[0];
}
/**
 * @brief  写入 Z 轴灵敏度调整值
 */
void ak8963SetAdjustmentZ(u8 z)
{
	i2cdevWriteByte(I2Cx, devAddr, AK8963_RA_ASAZ, z);
}

