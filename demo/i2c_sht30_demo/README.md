# I2C SHT30 温湿度传感器 Demo（教学用）

## 作用

在 Orange Pi 5 上演示完整的 Linux 用户态 I2C 通信流程：
通过 `/dev/i2c-3` 读取 SHT30 温湿度传感器。

## 学习目标

看完这个 Demo，你应该能回答：

1. I2C 总线通信需要哪几步？（open → ioctl → write → read → close）
2. SHT30 发送什么命令、返回什么数据？
3. 怎样把传感器的原始值换算成可读的温度和湿度？
4. CRC 校验是什么、怎么算？
5. Linux 用户态访问 I2C 需要哪些头文件和系统调用？

## 接线

| SHT30 引脚 | Orange Pi 5 引脚 |
|-----------|-----------------|
| VCC       | 1 (3.3V)       |
| GND       | 6 (GND)        |
| SDA       | 21 (i2c3-m0)   |
| SCL       | 19 (i2c3-m0)   |

## 编译

```bash
cd /home/orangepi/Project/mcp_server/demo/i2c_sht30_demo
make
```

## 运行

需要访问 `/dev/i2c-3` 的权限：

```bash
sudo ./sht30_demo
```

成功输出示例：

```
============================================
  SHT30 I2C 温湿度传感器读取 Demo
============================================

  I2C 总线: /dev/i2c-3
  传感器地址: 0x44

  [信息] 已选择 I2C 从设备地址 0x44
  [信息] 已发送测量命令 0x2400
  [信息] 等待 20ms 转换完成
  [信息] 收到 6 字节数据帧: 6a 37 68 85 df ff
  [信息] CRC 校验通过，数据完整

  ----- 测量结果 -----
  温度: 27.61 °C
  湿度: 52.29 %RH
  --------------------
```

## 文件说明

| 文件 | 说明 |
|------|------|
| `sht30_demo.cpp` | 主程序，包含全部 I2C 通信和 SHT30 协议逻辑 |
| `Makefile` | 编译脚本 |

## 和其他 I2C 传感器 Demo 的区别

这个 Demo 不依赖项目中的任何插件框架、MCP 协议、`nlohmann/json` 或 `cpp-httplib`，
只用 Linux 系统标准头文件（`fcntl.h`、`sys/ioctl.h`、`linux/i2c-dev.h`、`unistd.h`）。
适合作为学习 I2C 用户态编程的入门示例。
