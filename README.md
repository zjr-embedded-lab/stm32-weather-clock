# STM32F407 天气时钟

这是一个基于 **STM32F407 + FreeRTOS + LVGL** 的天气时钟项目，使用 ST7789 竖屏显示时间、日期、城市天气、室内温湿度和系统运行状态。

## 功能

- 240 x 320 ST7789 彩屏显示
- LVGL 表盘风格主界面
- ESP AT 指令联网获取天气
- 显示时间、日期、城市、天气、室外温度
- AHT20 采集室内温度和湿度
- 显示 FreeRTOS heap 剩余内存
- 支持多个城市切换
- 保留 bootloader 工程，用于后续固件升级流程

## 项目结构

```text
app/                 应用逻辑、页面、图片和字体资源
driver/              ST7789、ESP AT、AHT20、RTC、W25Q128 等驱动
firmware/            STM32 CMSIS 和标准外设库
middleware/          LVGL 和中间件配置
third_lib/           FreeRTOS
mdk/                 Keil MDK 主程序工程
bootloader/          Keil MDK Bootloader 工程
resources/images/    图片源文件
resources/design/    设计参考图
tools/               图片转换等工具脚本
```

## 编译方式

使用 Keil 打开主工程：

```text
mdk/stm32f407.uvprojx
```

编译目标：

```text
stm32f407
```

Bootloader 是独立工程：

```text
bootloader/bootloader.uvprojx
```

## 图片资源转换

项目中的图片最终会转换成 RGB565 格式的 C 数组，生成文件放在：

```text
app/image/
```

背景图转换示例：

```powershell
python tools\convert_image_rgb565.py resources\images\bg_watch.png app\image\bg_watch.c --symbol bg_watch --width 240 --height 320
```

图标如果有白色背景，可以使用扣白参数：

```powershell
python tools\convert_image_rgb565.py resources\images\metric_hum.png app\image\metric_hum.c --symbol metric_hum --width 32 --height 32 --key-white --matte 0D1520
```

## 当前 UI 资源

当前主界面主要使用这些资源：

- `bg_watch`：背景图
- `weather_*`：天气图标
- `metric_temp`：室温图标
- `metric_hum`：湿度图标
- `metric_heap`：内存图标
- `lv_font_chinese_20`：中文显示字体
- `lv_font_source_han_sans_sc_16_cjk`：日期中文字体

## GitHub 上传说明

项目已经通过 `.gitignore` 忽略 Keil 编译产物和本地配置，例如：

- `Objects/`
- `Listings/`
- `DebugConfig/`
- `RTE/`
- `*.uvoptx`
- `*.uvguix.*`
- `.vscode/`

初始化 Git 并提交：

```powershell
git init
git add .
git commit -m "Initial weather clock project"
```

关联 GitHub 仓库并推送：

```powershell
git remote add origin 你的仓库地址
git branch -M main
git push -u origin main
```

## 说明

本项目目前重点是天气时钟主界面和基础联网天气显示。当前界面统一使用 LVGL 创建。
