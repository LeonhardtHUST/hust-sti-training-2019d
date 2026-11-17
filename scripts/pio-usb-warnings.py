"""
CubeMX 生成的 USB_Device 代码里有两处 ST 厂商胶水的告警，没法在 USER CODE 块内修：
  - usbd_desc.c：CDC_Desc 的初始化没写 GetBOSDescriptor（新版 ST 头文件新增末尾字段）；
  - usbd_conf.c：USBD_static_malloc / USBD_static_free 的参数未使用。
两处都在 CubeMX 生成代码的非 USER CODE 区域，重新生成会覆盖，手改不算数。
按 AGENTS「严格告警只施加于工程源码」的约定，这里只对 USB_Device/** 追加
-Wno-unused-parameter、-Wno-missing-field-initializers；-Wall -Wextra -Werror
以及其它告警保持原样，Core/Src、app/src、Middlewares/ 继续走 build_src_flags，
不引入全局 -Wno-，也不删 -Werror。

注意：Middlewares/ST/STM32_USB_Device_Library 的路径里也含 "USB_Device" 字样，
所以这里按路径分段精确匹配工程目录 USB_Device/，而不是用 "*USB_Device*" 通配。
"""

Import("env")
import re


USB_DEVICE_RELAX_FLAGS = [
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers",
]


def _is_project_usb_device_dir(path):
    """只认工程目录 USB_Device/ 下的源文件，不匹配 Middlewares/ST/STM32_USB_Device_Library/。"""
    return "USB_Device" in re.split(r"[\\/]", path)


def _relax_usb_warnings(env, node):
    """给工程目录 USB_Device/** 的源文件换一份追加了降级开关的编译环境。"""
    if not _is_project_usb_device_dir(node.srcnode().get_path()):
        return node
    usb_env = env.Clone()
    usb_env.AppendUnique(CCFLAGS=USB_DEVICE_RELAX_FLAGS)
    return usb_env.Object(node)


env.AddBuildMiddleware(_relax_usb_warnings)
