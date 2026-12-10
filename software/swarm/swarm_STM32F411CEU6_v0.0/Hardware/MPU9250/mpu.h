#ifndef __MPU_H
#define __MPU_H

/**
 ******************************************************************************
 * @文件    mpu.h
 * @说明    MPU 系列运动传感器（MPU6050 / MPU6500 / MPU9250 等）
 *          寄存器地址定义表
 * @备注    1. "RA" = Register Address，即寄存器地址；
 *             "RF" = Register Flag，即寄存器标志位
 *          2. 位段说明格式：[位号] 位段名（含义）
 *          3. 本文件只包含宏定义与枚举，不含可执行代码，
 *             寄存器含义以 InvenSense 官方寄存器手册为准
 ******************************************************************************
 */

/*==================== MPU6050 专用寄存器 ====================*/
// WHO_AM_I：器件身份识别寄存器，读取返回值可判断具体型号
#define MPU_RA_WHO_AM_I         0x75
#define MPU_RA_WHO_AM_I_LEGACY  0x00

// RA = Register Address（寄存器地址）：以下为完整寄存器地址表

/*------------ 陀螺仪偏移微调寄存器（工厂标定相关） ------------*/
// X/Y/Z 轴陀螺仪偏移微调：[7] PWR_MODE 功耗模式, [6:1] 偏移微调值, [0] OTP_BNK_VLD OTP存储库有效标志
#define MPU_RA_XG_OFFS_TC       0x00    //[7] PWR_MODE 功耗模式, [6:1] XG_OFFS_TC X轴陀螺仪偏移微调, [0] OTP_BNK_VLD OTP存储库有效
#define MPU_RA_YG_OFFS_TC       0x01    //[7] PWR_MODE 功耗模式, [6:1] YG_OFFS_TC Y轴陀螺仪偏移微调, [0] OTP_BNK_VLD OTP存储库有效
#define MPU_RA_ZG_OFFS_TC       0x02    //[7] PWR_MODE 功耗模式, [6:1] ZG_OFFS_TC Z轴陀螺仪偏移微调, [0] OTP_BNK_VLD OTP存储库有效
// X/Y/Z 轴精细增益微调寄存器：[7:0] 精细增益值
#define MPU_RA_X_FINE_GAIN      0x03    //[7:0] X_FINE_GAIN X轴精细增益
#define MPU_RA_Y_FINE_GAIN      0x04    //[7:0] Y_FINE_GAIN Y轴精细增益
#define MPU_RA_Z_FINE_GAIN      0x05    //[7:0] Z_FINE_GAIN Z轴精细增益
/*------------ 加速度计偏移寄存器（16 位，高字节在前） ------------*/
// X/Y/Z 轴加速度计偏移：[15:0] 偏移值（由 H 高字节与 L_TC 低字节寄存器拼接而成）
#define MPU_RA_XA_OFFS_H        0x06    //[15:0] XA_OFFS X轴加速度计偏移
#define MPU_RA_XA_OFFS_L_TC     0x07
#define MPU_RA_YA_OFFS_H        0x08    //[15:0] YA_OFFS Y轴加速度计偏移
#define MPU_RA_YA_OFFS_L_TC     0x09
#define MPU_RA_ZA_OFFS_H        0x0A    //[15:0] ZA_OFFS Z轴加速度计偏移
#define MPU_RA_ZA_OFFS_L_TC     0x0B
// 产品 ID 寄存器
#define MPU_RA_PRODUCT_ID       0x0C    // Product ID Register 产品ID寄存器
/*------------ 陀螺仪用户偏移寄存器（16 位） ------------*/
// X/Y/Z 轴陀螺仪用户偏移：[15:0] 用户设定偏移值（H 高字节 + L 低字节）
#define MPU_RA_XG_OFFS_USRH     0x13    //[15:0] XG_OFFS_USR X轴陀螺仪用户偏移
#define MPU_RA_XG_OFFS_USRL     0x14
#define MPU_RA_YG_OFFS_USRH     0x15    //[15:0] YG_OFFS_USR Y轴陀螺仪用户偏移
#define MPU_RA_YG_OFFS_USRL     0x16
#define MPU_RA_ZG_OFFS_USRH     0x17    //[15:0] ZG_OFFS_USR Z轴陀螺仪用户偏移
#define MPU_RA_ZG_OFFS_USRL     0x18
/*------------ 采样与滤波配置寄存器 ------------*/
// 采样率分频器：传感器输出率 = 内部采样率 / (1 + 分频值)
#define MPU_RA_SMPLRT_DIV       0x19
// 配置寄存器：DLPF 数字低通滤波带宽选择 + 外部 FSYNC 同步模式
#define MPU_RA_CONFIG           0x1A
// 陀螺仪配置：满量程范围选择（±250/500/1000/2000 dps）
#define MPU_RA_GYRO_CONFIG      0x1B
// 加速度计配置：满量程范围选择（±2/4/8/16 g）
#define MPU_RA_ACCEL_CONFIG     0x1C
/*------------ 运动与自由落体检测寄存器 ------------*/
// 自由落体阈值寄存器
#define MPU_RA_FF_THR           0x1D
// 自由落体持续时间寄存器
#define MPU_RA_FF_DUR           0x1E
// 运动检测阈值寄存器
#define MPU_RA_MOT_THR          0x1F
// 运动检测持续时间寄存器
#define MPU_RA_MOT_DUR          0x20
// 静止（零运动）检测阈值寄存器
#define MPU_RA_ZRMOT_THR        0x21
// 静止（零运动）检测持续时间寄存器
#define MPU_RA_ZRMOT_DUR        0x22
/*------------ FIFO 与 I2C 主机相关寄存器 ------------*/
// FIFO 使能：选择哪些传感器数据写入 FIFO
#define MPU_RA_FIFO_EN          0x23
// I2C 主机控制：主机时钟频率、多主机模式等
#define MPU_RA_I2C_MST_CTRL     0x24
// I2C 从机 0：器件地址 / 内部寄存器地址 / 传输控制
#define MPU_RA_I2C_SLV0_ADDR    0x25
#define MPU_RA_I2C_SLV0_REG     0x26
#define MPU_RA_I2C_SLV0_CTRL    0x27
// I2C 从机 1：器件地址 / 内部寄存器地址 / 传输控制
#define MPU_RA_I2C_SLV1_ADDR    0x28
#define MPU_RA_I2C_SLV1_REG     0x29
#define MPU_RA_I2C_SLV1_CTRL    0x2A
// I2C 从机 2：器件地址 / 内部寄存器地址 / 传输控制
#define MPU_RA_I2C_SLV2_ADDR    0x2B
#define MPU_RA_I2C_SLV2_REG     0x2C
#define MPU_RA_I2C_SLV2_CTRL    0x2D
// I2C 从机 3：器件地址 / 内部寄存器地址 / 传输控制
#define MPU_RA_I2C_SLV3_ADDR    0x2E
#define MPU_RA_I2C_SLV3_REG     0x2F
#define MPU_RA_I2C_SLV3_CTRL    0x30
// I2C 从机 4：器件地址 / 内部寄存器 / 数据输出 / 传输控制 / 数据输入
#define MPU_RA_I2C_SLV4_ADDR    0x31
#define MPU_RA_I2C_SLV4_REG     0x32
#define MPU_RA_I2C_SLV4_DO      0x33
#define MPU_RA_I2C_SLV4_CTRL    0x34
#define MPU_RA_I2C_SLV4_DI      0x35
// I2C 主机状态：各从机传输完成 / 丢失仲裁等状态标志
#define MPU_RA_I2C_MST_STATUS   0x36
/*------------ 中断相关寄存器 ------------*/
// 中断引脚配置：电平 / 极性 / 锁存方式，以及 AUX I2C 旁路（BYPASS）使能位
#define MPU_RA_INT_PIN_CFG      0x37
// 中断使能：各中断源开关
#define MPU_RA_INT_ENABLE       0x38
// DMP 中断状态寄存器
#define MPU_RA_DMP_INT_STATUS   0x39
// 中断状态：读取各中断源触发标志
#define MPU_RA_INT_STATUS       0x3A
/*------------ 传感器数据输出寄存器（16 位，高字节在前） ------------*/
// 加速度计 X/Y/Z 轴数据（高 / 低字节）
#define MPU_RA_ACCEL_XOUT_H     0x3B
#define MPU_RA_ACCEL_XOUT_L     0x3C
#define MPU_RA_ACCEL_YOUT_H     0x3D
#define MPU_RA_ACCEL_YOUT_L     0x3E
#define MPU_RA_ACCEL_ZOUT_H     0x3F
#define MPU_RA_ACCEL_ZOUT_L     0x40
// 温度数据（高 / 低字节）
#define MPU_RA_TEMP_OUT_H       0x41
#define MPU_RA_TEMP_OUT_L       0x42
// 陀螺仪 X/Y/Z 轴数据（高 / 低字节）
#define MPU_RA_GYRO_XOUT_H      0x43
#define MPU_RA_GYRO_XOUT_L      0x44
#define MPU_RA_GYRO_YOUT_H      0x45
#define MPU_RA_GYRO_YOUT_L      0x46
#define MPU_RA_GYRO_ZOUT_H      0x47
#define MPU_RA_GYRO_ZOUT_L      0x48
// 外部传感器数据 0（I2C 主机从外部从机采回的数据区起始地址）
#define MPU_RA_EXT_SENS_DATA_00 0x49
/*------------ 其余控制寄存器 ------------*/
// 运动检测状态寄存器
#define MPU_RA_MOT_DETECT_STATUS    0x61
// I2C 从机 0 ~ 3 的数据输出寄存器
#define MPU_RA_I2C_SLV0_DO      0x63
#define MPU_RA_I2C_SLV1_DO      0x64
#define MPU_RA_I2C_SLV2_DO      0x65
#define MPU_RA_I2C_SLV3_DO      0x66
// I2C 主机延时控制：外部从机数据采样延时
#define MPU_RA_I2C_MST_DELAY_CTRL   0x67
// 信号路径复位：复位加速度计 / 陀螺仪 / 温度传感器的信号通路
#define MPU_RA_SIGNAL_PATH_RESET    0x68
// 运动检测控制：延时计数器控制等
#define MPU_RA_MOT_DETECT_CTRL      0x69
// 用户控制：DMP / FIFO / I2C 主机使能与复位等总开关
#define MPU_RA_USER_CTRL        0x6A
// 电源管理 1：器件复位、睡眠模式、循环模式、时钟源选择
#define MPU_RA_PWR_MGMT_1       0x6B
// 电源管理 2：各轴加速度计 / 陀螺仪休眠使能
#define MPU_RA_PWR_MGMT_2       0x6C
// 存储库选择（配合 MEM_START_ADDR 访问内部存储）
#define MPU_RA_BANK_SEL         0x6D
// 内部存储器起始地址
#define MPU_RA_MEM_START_ADDR   0x6E
// 内部存储器读写口
#define MPU_RA_MEM_R_W          0x6F
// DMP 配置寄存器 1 / 2
#define MPU_RA_DMP_CFG_1        0x70
#define MPU_RA_DMP_CFG_2        0x71
// FIFO 计数器（高 / 低字节）：指示 FIFO 中已存字节数
#define MPU_RA_FIFO_COUNTH      0x72
#define MPU_RA_FIFO_COUNTL      0x73
// FIFO 读写口
#define MPU_RA_FIFO_R_W         0x74
// 器件身份识别寄存器（与文件开头重复定义，保持原样）
#define MPU_RA_WHO_AM_I         0x75

// 查询掩码：WHO_AM_I 读值与本掩码相与后用于比对器件型号
#define MPU_INQUIRY_MASK   0x7E

// WHO_AM_I 寄存器期望返回值（适用于 MPU3050 / MPU6050 / MPU6500）
// MPU6500 系列器件 ID 常量
#define MPU6500_WHO_AM_I_CONST              (0x70)
// MPUx0x0 系列器件 ID 常量
#define MPUx0x0_WHO_AM_I_CONST              (0x68)

// RF = Register Flag（寄存器标志位）
// 数据就绪中断使能位（INT_ENABLE 寄存器 bit0）
#define MPU_RF_DATA_RDY_EN (1 << 0)


/*==================== 配置枚举定义 ====================*/
// 数字低通滤波器（LPF）带宽选择枚举
enum lpf_e {
    INV_FILTER_256HZ_NOLPF2 = 0,    // 256Hz 带宽，不使用二级滤波
    INV_FILTER_188HZ,               // 188Hz 带宽
    INV_FILTER_98HZ,                // 98Hz 带宽
    INV_FILTER_42HZ,                // 42Hz 带宽
    INV_FILTER_20HZ,                // 20Hz 带宽
    INV_FILTER_10HZ,                // 10Hz 带宽
    INV_FILTER_5HZ,                 // 5Hz 带宽
    INV_FILTER_2100HZ_NOLPF,        // 2100Hz 带宽，不滤波（仅陀螺仪 8kHz 输出时可用）
    NUM_FILTER                      // 滤波档位总数（哨兵项）
};
// 陀螺仪满量程范围（FSR = Full Scale Range）选择枚举
enum gyro_fsr_e {
    INV_FSR_250DPS = 0,             // ±250 度/秒
    INV_FSR_500DPS,                 // ±500 度/秒
    INV_FSR_1000DPS,                // ±1000 度/秒
    INV_FSR_2000DPS,                // ±2000 度/秒
    NUM_GYRO_FSR                    // 量程档位总数（哨兵项）
};
// 时钟源选择枚举
enum clock_sel_e {
    INV_CLK_INTERNAL = 0,           // 内部振荡时钟
    INV_CLK_PLL,                    // PLL 锁相环时钟（推荐，更稳定）
    NUM_CLK                         // 时钟源总数（哨兵项）
};
// 加速度计满量程范围选择枚举
enum accel_fsr_e {
    INV_FSR_2G = 0,                 // ±2g
    INV_FSR_4G,                     // ±4g
    INV_FSR_8G,                     // ±8g
    INV_FSR_16G,                    // ±16g
    NUM_ACCEL_FSR                   // 量程档位总数（哨兵项）
};

// 检测到的 MPU 传感器型号枚举
typedef enum {
    MPU_NONE,                       // 未检测到器件
    MPU_3050,                       // MPU3050
    MPU_60x0,                       // MPU60x0（I2C 接口）
    MPU_60x0_SPI,                   // MPU60x0（SPI 接口）
    MPU_65xx_I2C,                   // MPU65xx（I2C 接口）
    MPU_65xx_SPI                    // MPU65xx（SPI 接口）
} detectedMPUSensor_e;

// MPU6050 数据分辨率模式枚举
typedef enum {
    MPU_HALF_RESOLUTION,            // 半分辨率模式
    MPU_FULL_RESOLUTION             // 全分辨率模式
} mpu6050Resolution_e;

#endif

