# Atlas200 Pocket Buddy (V2.2 呼吸灯 + 卡尔曼滤波版)

纯板载、独立运行、零外部接线的 Atlas200DevBoard 实体虚拟宠物养成系统。

## 保留外设（共 6 类）

| 外设 | 引脚 / 设备 | sysfs 编号 / 地址 | 功能 |
|---|---|---|---|
| 轻触按键 S2 | `GPIO86` | `gpio457`（低电平有效） | 短按循环滚动底部菜单 `Feed -> Play -> Rest -> Reset` |
| 轻触按键 S3 | `GPIO85` | `gpio456`（低电平有效） | 短按确认执行动作（`Reset` 需连按两次确认；任意键可静音告警） |
| 白色 LED1 | `GPIO2` | `gpio500`（100 Hz 软件 PWM） | 情绪呼吸灯（开心明快 / 平静柔和 / 困倦慢呼吸）+ 互动/升级脉冲覆盖 |
| 白色 LED4 | `GPIO81` | `gpio452`（100 Hz 软件 PWM） | 异常告警呼吸灯（生病/受惊急促脉冲呼吸、闷热缓呼吸、饥饿/困倦常亮） |
| 无源蜂鸣器 | `GPIO57`（`U17`/`BELL`） | `gpio492`（停鸣拉低） | 2–3.2 kHz 精准方波：开机/按键滴声、异常提醒、受惊急鸣、三音阶升级、重置提示 |
| OLED 显示屏 | `I2C2` | `/dev/i2c-2`, `0x3C` | 128×64 单屏宠物表情、属性条与横向流动循环菜单 |
| 温湿度 SHT20 | `I2C2` | `/dev/i2c-2`, `0x40` | 非阻塞采集 + **一维卡尔曼滤波** + 自适应舒适度指数 `CI` |
| 加速度 ADXL345 | `SPI1 (CS1)` | `/dev/spidev0.1`（备选 `1.1`） | 零点校准 + **一维卡尔曼滤波** + 运动能量/冲击分级 |

> 注：根据《嵌入式系统实验指导书》，默认镜像中 `S4` (`GPIO58`)、`LED2` (`GPIO59`)、`LED3` (`GPIO60`) 暂不可用，代码已避开。

## 核心算法与成长规则

- **一维卡尔曼滤波（`Kalman1D`）**：对 `ADXL345` 双轴倾角与 `SHT20` 温湿度快通道执行标准预测-更新递归滤波，抑制桌面微振与传感器噪声，并结合条件冻结慢基线吸收主板发热温漂。
- **100 Hz 软件 PWM 呼吸灯**：独立低占用 PWM 线程同步调制 `LED1`/`LED4`，采用正弦平方伽马校正曲线模拟人眼自然的呼吸心跳亮度。
- **快速升级**：`LV.1 -> LV.2` 需亲密度 `20`，`LV.2 -> LV.3` 需亲密度 `50`（`Feed +5`、`Play +8`、`Rest +4`、摸头 `+6`、摇晃 `+8`），按钮冷却 `1s`。
- **双次确认重置**：通过 `S2` 滚动到 `Reset` 后，第一次按 `S3` 提示 `S3 again to RESET!`，4 秒内再按一次 `S3` 立即重置数值、等级与异常状态并立刻写入 `pet_save.txt`（中途按 `S2` 自动取消）。

## 目录结构

```text
atlas200_pocket_buddy/
├── CMakeLists.txt
├── README.md
├── include/
│   ├── pet_config.h   # 引脚、总线、算法阈值与养成参数集中配置
│   ├── sensor_algo.h  # ADXL345 姿态分级 & SHT20 自适应舒适度算法
│   ├── pet_core.h     # 四维状态机、迟滞判定、滚动菜单、重置与文本存档
│   ├── pet_ui.h       # 128x64 OLED 帧缓冲与 ASCII 预览
│   └── pet_hal.h      # GPIO / 高精度蜂鸣器线程 / I2C2 / SPI1 / --sim 模式
├── src/
│   ├── sensor_algo.c
│   ├── pet_core.c
│   ├── pet_ui.c
│   ├── pet_hal.c
│   └── main.c
└── tests/
    └── test_pet.c
```

## 编译与测试

```bash
mkdir -p build && cd build
cmake ..
make -j$(nproc)
ctest --output-on-failure -V
```

在 x86 宿主机上交叉编译至 Atlas200 (`aarch64`)：

```bash
cmake -DCROSS_COMPILE=ON ..
make -j$(nproc)
```

## 运行方式

### 1. 无硬件终端模拟（`--sim`）

```bash
./pocket_buddy --sim --save /tmp/pb_sim.txt
```

交互按键：`2`=S2 滚动切换，`3`=S3 确认，`p`=轻抚倾斜，`w`=摇晃玩耍，`k`=碰撞受惊，`h`=切换湿度突增，`e`=切换 SHT20 故障，`t`=快进 5 分钟衰减，`q`=保存并退出。

### 2. Atlas200DevBoard 真板运行与蜂鸣器自检

运行前检查清单：
1. 确认开发板外设拨码开关 `J3` 已向上拨至 `ON`；
2. 建议在 `root` 用户下运行（访问 `/sys/class/gpio`、`/dev/i2c-2`、`/dev/spidev0.1`）；
3. 排查蜂鸣器声音时，可先单独跑一次扫频测试（1500～4000 Hz）：

```bash
sudo ./pocket_buddy --test-buzzer
```

4. 正常启动（若板载 I2C/SPI 编号与默认值不同，可通过参数指定）：

```bash
sudo ./pocket_buddy --i2c /dev/i2c-2 --spi /dev/spidev0.1 --save pet_save.txt
```

可选参数：`--no-buzzer`（关闭蜂鸣器）、`--help`（查看帮助）。按 `Ctrl+C` 可安全保存进度并拉低蜂鸣器与 LED 后退出。
