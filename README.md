# BeautifyUI

供易语言调用的 **32 位** 美化 UI DLL：屏幕居中弹出信息框 + 自绘输入框。

## 分层调用（R8′）

| 层 | 文件 | 说明 |
|----|------|------|
| **DLL 底层** | `.DLL声明.txt` | 英文命令 `Beautify_MsgBox` / `Beautify_InputBox`，**全参数、不可空** |
| **业务封装** | `程序集_BeautifyUI.txt` | 中文 `信息框_自绘` / `输入框_自绘`，参数可空、带默认值 |
| **窗口示例** | `窗口程序集_启动窗口.txt` | 按钮事件调用 `示例_信息框` / `示例_输入框` |

业务代码只调 **封装子程序**，不要直接调 `.DLL命令`（除非确需全参）。

## 编译

1. Visual Studio 2022 打开 `BeautifyUI.slnx`
2. **Release | Win32**
3. 输出 `BeautifyUI\Release\BeautifyUI.dll`

## 易语言接入

1. `BeautifyUI.dll` 放到程序目录
2. 导入：`.DLL声明.txt`、`.常量.txt`、`程序集_BeautifyUI.txt`
3. 窗口散列导入 `窗口程序集_启动窗口.txt`（或自行在按钮里调封装子程序）

## 调用示例

```easylanguage
局_选择 ＝ 信息框_自绘 (“操作完成”, “数据已保存。”, #信息框_成功, “确  认&&取  消”, 15000, {  }, 0, 真, 假, 10, “微软雅黑”, 真)

局_成功 ＝ 输入框_自绘 (“请输入”, “请填写昵称：”, “”, 局_名称)
```

- 可 **按住标题栏拖动**（彩色顶栏区域）
- 输入框：**Enter** 确认，**Esc** 取消

## C++ 导出

- `Beautify_MsgBox` — 信息框
- `Beautify_InputBox` — 输入框

约定：`extern "C"` + `__stdcall`，文本 GBK，32 位。
