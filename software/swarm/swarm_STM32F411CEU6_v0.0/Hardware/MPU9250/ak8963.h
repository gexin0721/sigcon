#ifndef _AK8963_H_
#define _AK8963_H_
#include <sys.h>
#include "i2cdev.h"
#include <stdint.h>

/**
 ******************************************************************************
 * @文件    ak8963.h
 * @说明    AK8963 三轴磁力计（电子罗盘）寄存器地址与配置宏定义
 *          AK8963 是 MPU9250 内部集成的磁力计芯片，通过 MPU 的
 *          AUX I2C 旁路（BYPASS）模式直接访问，I2C 从机地址 0x0C
 * @备注    寄存器数据为小端序（低字节在前），与 MPU 主芯片的
 *          高字节在前相反，读取磁场数据时需特别注意字节顺序
 ******************************************************************************
 */

/*==================== 器件 I2C 地址定义 ====================*/
// AK8963 的 I2C 地址由 CAD0/CAD1 引脚电平决定，共 4 种组合：
#define AK8963_ADDRESS_00         0x0C
#define AK8963_ADDRESS_01         0x0D
#define AK8963_ADDRESS_10         0x0E // InvenSense MPU-6050 评估板的默认地址
#define AK8963_ADDRESS_11         0x0F
// 默认器件地址（MPU9250 内部磁力计使用 0x0C）
#define AK8963_DEFAULT_ADDRESS    AK8963_ADDRESS_00

/*==================== 寄存器地址定义（RA = Register Address） ====================*/
#define AK8963_RA_WIA             0x00 // WIA：器件 ID 寄存器，固定返回 0x48
#define AK8963_RA_INFO            0x01 // INFO：器件信息寄存器
#define AK8963_RA_ST1             0x02 // ST1：状态寄存器 1，含 DRDY 数据就绪标志
#define AK8963_RA_HXL             0x03 // HXL：X 轴磁场数据低字节（小端序，低字节在前）
#define AK8963_RA_HXH             0x04 // HXH：X 轴磁场数据高字节
#define AK8963_RA_HYL             0x05 // HYL：Y 轴磁场数据低字节
#define AK8963_RA_HYH             0x06 // HYH：Y 轴磁场数据高字节
#define AK8963_RA_HZL             0x07 // HZL：Z 轴磁场数据低字节
#define AK8963_RA_HZH             0x08 // HZH：Z 轴磁场数据高字节
#define AK8963_RA_ST2             0x09 // ST2：状态寄存器 2，含 HOFL 溢出与 DERR 错误标志
#define AK8963_RA_CNTL            0x0A // CNTL：控制寄存器，选择工作模式与分辨率
#define AK8963_RA_RSV             0x0B // 保留寄存器，禁止使用（RESERVED, DO NOT USE）
#define AK8963_RA_ASTC            0x0C // ASTC：自检控制寄存器
#define AK8963_RA_TS1             0x0D // 出厂测试寄存器，禁止使用（SHIPMENT TEST, DO NOT USE）
#define AK8963_RA_TS2             0x0E // 出厂测试寄存器，禁止使用（SHIPMENT TEST, DO NOT USE）
#define AK8963_RA_I2CDIS          0x0F // I2CDIS：I2C 总线禁止寄存器
#define AK8963_RA_ASAX            0x10 // ASAX：X 轴灵敏度调整值（存于 Fuse ROM）
#define AK8963_RA_ASAY            0x11 // ASAY：Y 轴灵敏度调整值（存于 Fuse ROM）
#define AK8963_RA_ASAZ            0x12 // ASAZ：Z 轴灵敏度调整值（存于 Fuse ROM）

/*==================== 状态寄存器位定义 ====================*/
// ST1 寄存器 bit0：DRDY 数据就绪标志（1 = 新数据可读）
#define AK8963_ST1_DRDY_BIT       0

// ST2 寄存器 bit3：HOFL 磁力计溢出标志（1 = 本次数据溢出无效）
#define AK8963_ST2_HOFL_BIT       3
// ST2 寄存器 bit2：DERR 数据错误标志
#define AK8963_ST2_DERR_BIT       2

/*==================== CNTL 控制寄存器位段定义 ====================*/
// CNTL 寄存器模式字段：从 bit3 开始，宽度 4 位
#define AK8963_CNTL_MODE_BIT      3
#define AK8963_CNTL_MODE_LENGTH   4

/*==================== 工作模式定义（写入 CNTL 寄存器模式字段） ====================*/
#define AK8963_MODE_POWERDOWN     0x00 // 断电模式：内部晶振停止，不进行测量
#define AK8963_MODE_SINGLE        0x01 // 单次测量模式：测量一次后自动回到断电模式
#define AK8963_MODE_CONT1         0x02 // 连续测量模式 1：按固定周期持续测量
#define AK8963_MODE_CONT2         0x06 // 连续测量模式 2：按更快的固定周期持续测量
#define AK8963_MODE_EXTTRIG       0x04 // 外部触发测量模式：由外部信号触发单次测量
#define AK8963_MODE_SELFTEST      0x08 // 自检模式：内部自激磁场源产生测试磁场
#define AK8963_MODE_FUSEROM       0x0F // Fuse ROM 访问模式：读取灵敏度调整值（ASAX~ASAZ）
#define AK8963_MODE_14BIT         0x00 // 14 位输出分辨率（与测量模式位组合使用）
#define AK8963_MODE_16BIT         0x10 // 16 位输出分辨率（与测量模式位组合使用）

/*==================== 自检控制与 I2C 禁止位定义 ====================*/
// ASTC 寄存器 bit6：自检使能位（1 = 使能内部自激磁场源）
#define AK8963_ASTC_SELF_BIT      6

#define AK8963_I2CDIS			0x1B    // I2CDIS 寄存器的禁止位段值
#define AK8963_I2CDIS_BIT         0      // I2CDIS 寄存器禁止位：bit0

/*==================== 自检结果判定上下限 ====================*/
// 自检模式下 X/Y/Z 轴测量值的合法区间，超出区间则判定自检失败
#define AK8963_ST_X_MIN           (s16)(-200)
#define AK8963_ST_X_MAX           (s16)(200)
#define AK8963_ST_Y_MIN           (s16)(-200)
#define AK8963_ST_Y_MAX           (s16)(200)
#define AK8963_ST_Z_MIN           (s16)(-3200)
#define AK8963_ST_Z_MAX           (s16)(-800)

// 磁通密度换算系数：原始读数换算为毫高斯（mG）时使用的系数
#define MAG_GAUSS_PER_LSB		(float)(666.7f)

/*==================== 对外接口函数声明 ====================*/
// 初始化 AK8963：记录 I2C 设备指针与器件地址（isInit 防止重复初始化）
void ak8963Init(I2C_Dev *i2cPort);
// 测试 I2C 连接：读取 WIA 寄存器并校验是否为 0x48
bool ak8963TestConnection(void);
// AK8963 自检：进入自检模式测量并按上下限判定 X/Y/Z 轴
bool ak8963SelfTest(void);	/*AK8963自检*/

// 读取器件 ID（WIA 寄存器）
uint8_t ak8963GetDeviceID(void);	// WIA 寄存器
// 读取器件信息（INFO 寄存器）
uint8_t ak8963GetInfo(void);		// INFO 寄存器
// 读取数据就绪标志（ST1 寄存器 DRDY 位）
uint8_t ak8963GetDataReady(void);	// ST1 寄存器

// 一次性读取 X/Y/Z 三轴磁场数据（H* 寄存器，注意小端序拼装）
// H* 寄存器
void ak8963GetHeading(s16 *x, s16 *y, s16 *z);
// 单次触发测量并读取 X 轴磁场数据
s16 ak8963GetHeadingX(void);
// 单次触发测量并读取 Y 轴磁场数据
s16 ak8963GetHeadingY(void);
// 单次触发测量并读取 Z 轴磁场数据
s16 ak8963GetHeadingZ(void);

// 读取磁力计溢出标志（ST2 寄存器 HOFL 位），读 ST2 会顺带清除 ST1 标志
// ST2 寄存器
bool ak8963GetOverflowStatus(void);// ST2 寄存器
// 读取数据错误标志（ST2 寄存器 DERR 位）
bool ak8963GetDataError(void);

// 读取当前工作模式（CNTL 寄存器）
uint8_t ak8963GetMode(void);// CNTL 寄存器
// 设置工作模式（写入 CNTL 寄存器）
void ak8963SetMode(u8 mode);
// 复位 AK8963：将模式字段写为断电模式
void ak8963Reset(void);

// 使能/关闭内部自检磁场源（ASTC 寄存器 SELF 位）
void ak8963SetSelfTest(bool enabled);// ASTC 寄存器

// 禁止 AK8963 的 I2C 接口（I2CDIS 寄存器，慎用）
void ak8963DisableI2C(void); // I2CDIS

// 读取 X/Y/Z 轴灵敏度调整值（ASA* 寄存器，需在 Fuse ROM 模式下）
// ASA* 寄存器
void ak8963GetAdjustment(s8 *x, s8 *y, s8 *z);
// 写入 X/Y/Z 轴灵敏度调整值
void ak8963SetAdjustment(s8 x, s8 y, s8 z);
uint8_t ak8963GetAdjustmentX(void);
void ak8963SetAdjustmentX(u8 x);
uint8_t ak8963GetAdjustmentY(void);
void ak8963SetAdjustmentY(u8 y);
uint8_t ak8963GetAdjustmentZ(void);
void ak8963SetAdjustmentZ(u8 z);

#endif /* _AK8963_H_ */
