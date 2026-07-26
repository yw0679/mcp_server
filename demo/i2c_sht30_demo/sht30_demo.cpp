// ============================================================
// SHT30 I2C 温湿度传感器读取 Demo（教学用）
// ============================================================
//
// 使用场景：在 Orange Pi 5（RK3588S）上通过 /dev/i2c-3
// 读取 SHT30 温湿度传感器的当前值。
//
// 接线（Orange Pi 5 26-pin 排针）：
//   SHT30 VCC → 引脚 1  (3.3V)
//   SHT30 GND → 引脚 6  (GND)
//   SHT30 SDA → 引脚 21 (i2c3-m0 SDA)
//   SHT30 SCL → 引脚 19 (i2c3-m0 SCL)
//
// 注释标记说明：
//   [I2C 通用] = Linux I2C 用户态编程的通用知识，换任何 I2C 传感器都一样
//   [SHT30 专用] = SHT30 数据手册规定的值，换传感器必须修改
//
// 编译与运行：
//   make          # 编译
//   sudo ./sht30_demo   # 运行（需要访问 /dev/i2c-3 的权限）
//
// ============================================================

#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <thread>

#include <fcntl.h>       // open()
#include <linux/i2c-dev.h>  // I2C_SLAVE 常量
#include <sys/ioctl.h>   // ioctl()
#include <unistd.h>      // read(), write(), close()

// ============================================================
// 第 1 部分：常量定义
// ============================================================
//
// 标注了 [SHT30 专用] 的常量来自传感器数据手册，
// 换一个传感器型号就要全部修改。
// 标注了 [I2C 通用] 的常量由硬件平台决定，换传感器通常不用改。

// [SHT30 专用] 传感器的 I2C 地址。
// ADDR 引脚接 GND 时为 0x44，接 VCC 时为 0x45。
// 来自数据手册 "I2C slave address" 章节。
constexpr int kSensorAddress = 0x44;

// [I2C 通用] I2C 总线设备文件路径。
// Orange Pi 5 启用 i2c3-m0 overlay 后对应 /dev/i2c-3。
// 换传感器不用改，换 I2C 总线才改（如 /dev/i2c-1）。
constexpr char kI2cDevicePath[] = "/dev/i2c-3";

// [SHT30 专用] 测量命令：0x2400
// 高字节 0x24 = 命令码（周期数据采集模式，中等重复性）
// 低字节 0x00 = 命令参数（启用时钟延展）
// 来自数据手册 "Command table" 表格。
constexpr uint8_t kMeasureCmd[2] = {0x24, 0x00};

// [SHT30 专用] 发送测量命令后需要等待传感器完成转换。
// SHT30 在中等重复性模式下典型转换时间为 12.5ms，
// 这里等待 20ms 留出余量。
// 来自数据手册 "Measurement duration" 表格。
constexpr int kMeasurementDelayMs = 20;

// [SHT30 专用] 一帧数据的字节数。
// SHT30 每次测量返回 6 字节：
//   [温度高字节] [温度低字节] [温度CRC] [湿度高字节] [湿度低字节] [湿度CRC]
// 来自数据手册 "Read sequence" 时序图。
constexpr int kFrameSize = 6;

// ============================================================
// 第 2 部分：CRC-8 校验（Sensirion 标准算法）
// ============================================================
//
// [SHT30 专用]
// SHT30 为温度和湿度各附加了一个字节的 CRC-8 校验。
// 多项式: x^8 + x^5 + x^4 + 1  (即 0x31)
// 初始值: 0xFF
// 来自数据手册 "CRC Checksum" 章节。
// 注意：不是所有 I2C 传感器都有 CRC，就算有，多项式也可能不同。
//
// 计算范围：
//   - 温度 CRC：字节 [0..1] → 校验字节 2
//   - 湿度 CRC：字节 [3..4] → 校验字节 5

uint8_t ComputeCrc8(const uint8_t* data, size_t length) {
    uint8_t crc = 0xFF;  // CRC 初始值

    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];   // 异或当前字节

        // 逐位处理 8 个比特
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x80) {
                // 最高位为 1：左移后与多项式 0x31 异或
                crc = (crc << 1) ^ 0x31;
            } else {
                // 最高位为 0：直接左移
                crc = (crc << 1);
            }
        }
    }

    return crc;
}

// 验证 6 字节帧中的两个 CRC 字段。
// 返回 true 表示校验通过，false 表示数据损坏。
bool ValidateFrameCrc(const uint8_t frame[6]) {
    // 验证温度 CRC（帧前 2 字节 → 第 3 字节）
    uint8_t temp_crc = ComputeCrc8(&frame[0], 2);
    if (temp_crc != frame[2]) {
        std::cerr << "  [错误] 温度 CRC 校验失败"
                  << " (期望值=" << std::hex << (int)temp_crc
                  << ", 实际值=" << (int)frame[2] << ")\n";
        return false;
    }

    // 验证湿度 CRC（帧第 4~5 字节 → 第 6 字节）
    uint8_t hum_crc = ComputeCrc8(&frame[3], 2);
    if (hum_crc != frame[5]) {
        std::cerr << "  [错误] 湿度 CRC 校验失败"
                  << " (期望值=" << std::hex << (int)hum_crc
                  << ", 实际值=" << (int)frame[5] << ")\n";
        return false;
    }

    return true;
}

// ============================================================
// 第 3 部分：原始值 → 物理量 换算
// ============================================================
//
// [SHT30 专用]
// SHT30 返回的 16 位原始值与物理量的换算公式，来自数据手册
// "Conversion of signal output" 章节。
// 换传感器后这里的公式要换成新的数据手册给出的公式。
//
//   温度 (°C)  = -45 + 175 × (raw / 65535)
//   湿度 (%RH) = 100 × (raw / 65535)

double ConvertTemperatureC(const uint8_t frame[6]) {
    // 拼合温度的高字节和低字节
    uint16_t raw = (frame[0] << 8) | frame[1];
    return -45.0 + 175.0 * (double)raw / 65535.0;
}

double ConvertHumidityPct(const uint8_t frame[6]) {
    // 拼合湿度的高字节和低字节
    uint16_t raw = (frame[3] << 8) | frame[4];
    return 100.0 * (double)raw / 65535.0;
}

// ============================================================
// 第 4 部分：I2C 通信流程（核心）
// ============================================================
//
// 下面的函数 ReadSht30 实现了读取 SHT30 的完整流程。
// 步骤 1~6（open → ioctl → write → sleep → read → close）
// 是所有 I2C 设备的通用模板，换传感器只需要改中间的具体参数。
//
// Linux i2c-dev 用户态接口：通过标准的文件 I/O 访问 I2C 总线。
// 调用链：[I2C 通用]
//   open("/dev/i2c-3")                    → 打开 I2C 总线
//   ioctl(fd, I2C_SLAVE, 0x44)            → 选择从设备地址
//   write(fd, {0x24, 0x00}, 2)            → 发送测量命令 [发什么命令是 SHT30 的事]
//   usleep(20000)                         → 等待转换完成 [等多久是 SHT30 的事]
//   read(fd, buffer, 6)                   → 读取数据帧 [读几字节、怎么解析是 SHT30 的事]
//   close(fd)                             → 关闭总线

bool ReadSht30(double& temperature_c, double& humidity_pct) {
    // ----------------------------------------------------------
    // 步骤 1：打开 I2C 总线设备  [I2C 通用]
    // ----------------------------------------------------------
    // O_RDWR   = 可读可写
    // O_CLOEXEC = 执行 exec 时自动关闭此 fd，防止泄漏给子进程
    // 换传感器不用改这里（除非换了不同的总线号）。
    int fd = ::open(kI2cDevicePath, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        std::cerr << "  [错误] 无法打开 " << kI2cDevicePath
                  << " (errno=" << errno << ": " << std::strerror(errno) << ")\n";
        std::cerr << "  [提示] 请确认 i2c3-m0 overlay 已启用，且当前用户有权限访问。\n";
        return false;
    }

    // ----------------------------------------------------------
    // 步骤 2：选择 I2C 从设备地址  [I2C 通用框架 / SHT30 专用值]
    // ----------------------------------------------------------
    // ioctl + I2C_SLAVE 是所有 I2C 通信的标准做法（通用框架）。
    // 但 kSensorAddress = 0x44 是 SHT30 的专用值（换传感器要改地址）。
    if (::ioctl(fd, I2C_SLAVE, kSensorAddress) < 0) {
        std::cerr << "  [错误] 设置 I2C 从设备地址 0x" << std::hex << kSensorAddress
                  << " 失败 (errno=" << errno << ": " << std::strerror(errno) << ")\n";
        ::close(fd);
        return false;
    }
    std::cout << "  [信息] 已选择 I2C 从设备地址 0x" << std::hex << kSensorAddress << "\n";

    // ----------------------------------------------------------
    // 步骤 3：发送测量命令  [I2C 通用框架 / SHT30 专用内容]
    // ----------------------------------------------------------
    // "用 write 向从设备发数据" 是 I2C 通用做法。
    // 但发什么数据是 SHT30 决定的。
    // 这里发的是 2 字节命令 0x2400，换传感器后要改成数据手册规定的命令。
    ssize_t written = ::write(fd, kMeasureCmd, sizeof(kMeasureCmd));
    if (written != sizeof(kMeasureCmd)) {
        std::cerr << "  [错误] 发送测量命令失败"
                  << " (写入 " << written << " 字节，期望 " << sizeof(kMeasureCmd) << ")\n";
        ::close(fd);
        return false;
    }
    std::cout << "  [信息] 已发送测量命令 0x2400\n";

    // ----------------------------------------------------------
    // 步骤 4：等待传感器完成测量转换  [SHT30 专用]
    // ----------------------------------------------------------
    // 传感器通常需要一段转换时间才能把数据准备好。
    // "需要等"是通用概念，但 "等多久" 是 SHT30 数据手册规定的。
    // 换传感器后要查手册更新这个延时时长。
    std::this_thread::sleep_for(std::chrono::milliseconds(kMeasurementDelayMs));
    std::cout << "  [信息] 等待 " << kMeasurementDelayMs << "ms 转换完成\n";

    // ----------------------------------------------------------
    // 步骤 5：读取数据帧  [I2C 通用框架 / SHT30 专用长度]
    // ----------------------------------------------------------
    // "用 read 从从设备读数据" 是 I2C 通用做法。
    // 但读多少字节、怎么解析，由 SHT30 数据手册规定的帧格式决定。
    // SHT30 每次测量返回 6 字节，换传感器后这个长度和解析方式都要改。
    uint8_t frame[kFrameSize] = {};
    ssize_t bytes_read = ::read(fd, frame, kFrameSize);
    if (bytes_read != kFrameSize) {
        std::cerr << "  [错误] 读取传感器数据失败"
                  << " (读取 " << bytes_read << " 字节，期望 " << kFrameSize << ")\n";
        ::close(fd);
        return false;
    }

    // 打印收到的原始 6 字节数据
    std::cout << "  [信息] 收到 6 字节数据帧:";
    for (int i = 0; i < kFrameSize; ++i) {
        std::cout << " " << std::hex << std::setw(2) << std::setfill('0')
                  << (int)frame[i];
    }
    std::cout << "\n";

    // ----------------------------------------------------------
    // 步骤 6：关闭 I2C 总线  [I2C 通用]
    // ----------------------------------------------------------
    // 用完文件描述符就要关闭，和普通文件操作一样。
    // 换传感器不用改。
    ::close(fd);

    // ----------------------------------------------------------
    // 步骤 7：CRC 校验  [SHT30 专用]
    // ----------------------------------------------------------
    // SHT30 在每段数据后面附加了一个字节的 CRC 校验。
    // 如果换了一个不带 CRC 的传感器，这段可以删掉。
    // 如果换了个带不同 CRC 算法的传感器，这段要重写。
    if (!ValidateFrameCrc(frame)) {
        std::cerr << "  [错误] 数据帧 CRC 校验未通过，数据可能已损坏。\n";
        return false;
    }
    std::cout << "  [信息] CRC 校验通过，数据完整\n";

    // ----------------------------------------------------------
    // 步骤 8：换算为物理量  [SHT30 专用]
    // ----------------------------------------------------------
    // 原始 16 位值要乘系数才能变成可读的温湿度。
    // 这个系数来自 SHT30 数据手册中的公式。
    // 换传感器后要改用新手册中的公式。
    temperature_c = ConvertTemperatureC(frame);
    humidity_pct = ConvertHumidityPct(frame);

    // [SHT30 专用] 合理性检查：数据手册标称量程
    if (temperature_c < -40.0 || temperature_c > 125.0) {
        std::cerr << "  [警告] 温度值 " << temperature_c
                  << "°C 超出 SHT30 标称量程 (-40~125°C)\n";
    }
    if (humidity_pct < 0.0 || humidity_pct > 100.0) {
        std::cerr << "  [警告] 湿度值 " << humidity_pct
                  << "% 超出 SHT30 标称量程 (0~100%)\n";
    }

    return true;
}

// ============================================================
// 第 5 部分：主函数
// ============================================================

int main() {
    std::cout << "============================================\n";
    std::cout << "  SHT30 I2C 温湿度传感器读取 Demo\n";
    std::cout << "============================================\n\n";

    std::cout << "  I2C 总线: " << kI2cDevicePath << "\n";
    std::cout << "  传感器地址: 0x" << std::hex << kSensorAddress << "\n\n";

    double temperature_c = 0.0;
    double humidity_pct = 0.0;

    if (ReadSht30(temperature_c, humidity_pct)) {
        std::cout << "\n  ----- 测量结果 -----\n";
        std::cout << "  温度: " << std::fixed << std::setprecision(2)
                  << temperature_c << " °C\n";
        std::cout << "  湿度: " << std::fixed << std::setprecision(2)
                  << humidity_pct << " %RH\n";
        std::cout << "  --------------------\n";
        return 0;
    } else {
        std::cerr << "\n  [失败] 读取 SHT30 失败，请检查接线和配置。\n";
        return 1;
    }
}
