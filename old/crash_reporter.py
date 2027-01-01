import sys
import traceback
import os
import datetime
import tkinter as tk
from tkinter import ttk, messagebox, scrolledtext
import subprocess
import threading
import queue
import json

# 全局队列，用于线程间通信
crash_queue = queue.Queue()

# 崩溃信息类
class CrashInfo:
    def __init__(self, exc_type, exc_value, exc_traceback):
        self.exc_type = exc_type
        self.exc_value = exc_value
        self.exc_traceback = exc_traceback

class CrashReporter:
    def __init__(self):
        # 日志目录
        self.log_dir = os.path.join(os.path.expanduser("~"), "AppData", "Roaming", "monster-siren-downloader", "logs")
        os.makedirs(self.log_dir, exist_ok=True)
        # 崩溃日志文件
        self.crash_log_file = os.path.join(self.log_dir, f"crash_{datetime.datetime.now().strftime('%Y%m%d_%H%M%S')}.log")
        # 应用程序路径
        self.app_path = os.path.abspath(sys.argv[0])
    
    def capture_crash(self, exc_type, exc_value, exc_traceback):
        """捕获崩溃信息"""
        # 生成崩溃日志
        crash_info = self._generate_crash_info(exc_type, exc_value, exc_traceback)
        
        # 保存崩溃日志到文件
        with open(self.crash_log_file, "w", encoding="utf-8") as f:
            f.write(crash_info)
        
        # 检查是否是独立运行的CrashRpt.exe
        if os.path.basename(sys.executable) == "CrashRpt.exe":
            # 直接显示崩溃报告对话框
            self._show_crash_dialog(crash_info)
        else:
            # 调用独立的CrashRpt.exe
            try:
                crash_rpt_path = os.path.join(os.path.dirname(sys.executable), "CrashRpt.exe")
                if not os.path.exists(crash_rpt_path):
                    # 如果CrashRpt.exe不存在，直接显示对话框
                    self._show_crash_dialog(crash_info)
                else:
                    # 调用CrashRpt.exe并传递崩溃信息
                    subprocess.Popen([crash_rpt_path, crash_info])
                    # 退出当前进程
                    sys.exit(1)
            except Exception as e:
                print(f"调用CrashRpt.exe时出错: {e}")
                # 出错时直接显示对话框
                self._show_crash_dialog(crash_info)
    
    def capture_thread_crash(self, args):
        """捕获子线程崩溃信息"""
        # 声明全局变量
        global crash_queue
        
        # 生成崩溃日志
        crash_info = self._generate_crash_info(args.exc_type, args.exc_value, args.exc_traceback)
        
        # 保存崩溃日志到文件
        with open(self.crash_log_file, "w", encoding="utf-8") as f:
            f.write(crash_info)
        
        # 检查是否是独立运行的CrashRpt.exe
        if os.path.basename(sys.executable) == "CrashRpt.exe":
            # 直接显示崩溃报告对话框
            self._show_crash_dialog(crash_info)
        else:
            # 调用独立的CrashRpt.exe
            try:
                crash_rpt_path = os.path.join(os.path.dirname(sys.executable), "CrashRpt.exe")
                if not os.path.exists(crash_rpt_path):
                    # 如果CrashRpt.exe不存在，将崩溃信息放入队列
                    crash_queue.put(crash_info)
                else:
                    # 调用CrashRpt.exe并传递崩溃信息
                    subprocess.Popen([crash_rpt_path, crash_info])
                    # 退出当前进程
                    sys.exit(1)
            except Exception as e:
                print(f"调用CrashRpt.exe时出错: {e}")
                # 出错时将崩溃信息放入队列
                crash_queue.put(crash_info)
    
    def _generate_crash_info(self, exc_type, exc_value, exc_traceback):
        """生成崩溃信息"""
        crash_time = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        
        # 收集系统信息
        system_info = self._get_system_info()
        
        # 收集异常信息
        exception_info = "\n".join(traceback.format_exception(exc_type, exc_value, exc_traceback))
        
        # 构建崩溃信息
        crash_info = f"""===============================================
崩溃报告
===============================================
崩溃时间: {crash_time}

系统信息:
{system_info}

异常信息:
{exception_info}
===============================================
"""
        
        return crash_info
    
    def _get_system_info(self):
        """获取系统信息"""
        import platform
        import sys
        
        system_info = f"操作系统: {platform.platform()}"
        system_info += f"\nPython版本: {platform.python_version()}"
        system_info += f"\n应用路径: {self.app_path}"
        system_info += f"\n当前目录: {os.getcwd()}"
        
        return system_info
    
    def _show_crash_dialog(self, crash_info):
        """显示崩溃报告对话框"""
        # 创建对话框
        root = tk.Tk()
        icon = tk.PhotoImage(file="crash.png")
        root.title("程序崩溃 - 崩溃报告")
        root.geometry("700x600")
        root.resizable(True, True)
        root.iconphoto(True, icon)
        
        # 顶部标题
        header_frame = ttk.Frame(root, padding="10")
        header_frame.pack(fill=tk.X, side=tk.TOP)
        
        ttk.Label(header_frame, text="很抱歉，塞壬唱片下载器 发生问题。给您带来的不便，我们深表歉意。", font=("微软雅黑", 12, "bold")).pack(side=tk.LEFT)
        
        # 中间内容
        content_frame = ttk.Frame(root, padding="10")
        content_frame.pack(fill=tk.BOTH, expand=True, side=tk.TOP)
        
        # 问题描述
        desc_frame = ttk.Frame(content_frame)
        desc_frame.pack(fill=tk.X, side=tk.TOP, pady=10)
        
        ttk.Label(desc_frame, text="在问题出现的时候您正在做什么:", font=("微软雅黑", 10)).pack(side=tk.LEFT)
        
        self.desc_text = scrolledtext.ScrolledText(desc_frame, height=5, width=80, wrap=tk.WORD)
        self.desc_text.pack(fill=tk.BOTH, expand=True, pady=5)
        
        # 崩溃日志
        log_frame = ttk.Frame(content_frame)
        log_frame.pack(fill=tk.BOTH, expand=True, side=tk.TOP, pady=10)
        
        log_header = ttk.Frame(log_frame)
        log_header.pack(fill=tk.X, side=tk.TOP)
        
        ttk.Label(log_header, text="崩溃日志:", font=("微软雅黑", 10)).pack(side=tk.LEFT)
        ttk.Button(log_header, text="保存日志", command=lambda: self._save_log(crash_info)).pack(side=tk.RIGHT, padx=5)
        
        self.log_text = scrolledtext.ScrolledText(log_frame, height=15, width=80, wrap=tk.WORD, state=tk.DISABLED)
        self.log_text.pack(fill=tk.BOTH, expand=True, pady=5)
        
        # 插入崩溃日志
        self.log_text.config(state=tk.NORMAL)
        self.log_text.insert(tk.END, crash_info)
        self.log_text.config(state=tk.DISABLED)
        
        # 底部按钮
        button_frame = ttk.Frame(root, padding="10")
        button_frame.pack(fill=tk.X, side=tk.BOTTOM)
        
        # 重启选项
        self.restart_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(button_frame, text="重启软件", variable=self.restart_var).pack(side=tk.LEFT, padx=10)
        
        # 发送错误报告选项
        self.send_report_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(button_frame, text="(我们喜欢有日志的报告,\n所以请勾选此项,\n以帮助我们修复这个问题!)\n发送错误报告", variable=self.send_report_var).pack(side=tk.LEFT, padx=10)
        
        # 按钮
        button_frame_right = ttk.Frame(button_frame)
        button_frame_right.pack(side=tk.RIGHT)
        
        ttk.Button(button_frame_right, text="关闭", command=lambda: self._on_close(root, False)).pack(side=tk.RIGHT, padx=5)
        ttk.Button(button_frame_right, text="提交报告并关闭", command=lambda: self._on_submit(root, crash_info)).pack(side=tk.RIGHT, padx=5)
        
        # 运行对话框
        root.mainloop()
    
    def _save_log(self, crash_info):
        """保存崩溃日志"""
        import tkinter.filedialog
        
        file_path = tkinter.filedialog.asksaveasfilename(
            defaultextension=".log",
            filetypes=[("日志文件", "*.log"), ("所有文件", "*.*")],
            initialfile=f"crash_{datetime.datetime.now().strftime('%Y%m%d_%H%M%S')}.log"
        )
        
        if file_path:
            with open(file_path, "w", encoding="utf-8") as f:
                f.write(crash_info)
            messagebox.showinfo("成功", f"日志已保存到: {file_path}")
    
    def _on_submit(self, root, crash_info):
        """提交报告并关闭"""
        # 获取用户描述
        user_desc = self.desc_text.get(1.0, tk.END).strip()
        
        # 如果用户提供了描述，将其添加到日志文件
        if user_desc:
            with open(self.crash_log_file, "a", encoding="utf-8") as f:
                f.write(f"\n用户描述:\n{user_desc}\n")
        
        # 如果选择发送错误报告
        if self.send_report_var.get():
            self._send_error_report(crash_info, user_desc)
        
        # 关闭对话框
        self._on_close(root, True)
    
    def _on_close(self, root, submitted):
        """关闭对话框"""
        # 记录操作
        with open(self.crash_log_file, "a", encoding="utf-8") as f:
            f.write(f"\n操作: {'提交报告' if submitted else '关闭'}")
            f.write(f"\n重启: {self.restart_var.get()}")
            f.write(f"\n发送错误报告: {self.send_report_var.get() if hasattr(self, 'send_report_var') else False}\n")
        
        # 关闭对话框
        root.destroy()
        
        # 如果需要重启
        if self.restart_var.get():
            self._restart_app()
        else:
            # 退出程序
            sys.exit(1)
    
    def _send_error_report(self, crash_info, user_desc):
        """发送错误报告到API"""
        try:
            import json
            import requests
            
            # 构建错误报告数据
            error_data = {
                "crash_info": crash_info,
                "user_description": user_desc,
                "timestamp": datetime.datetime.now().isoformat(),
                "app_path": self.app_path
            }
            
            # API端点（这里需要替换为实际的API地址）
            api_url = "https://crashpad.rhodesisland.xyz/api/error-report"
            
            # 发送POST请求
            response = requests.post(
                api_url,
                json=error_data,
                headers={"Content-Type": "application/json"},
                timeout=10
            )
            
            # 检查响应
            if response.status_code == 200:
                print("错误报告发送成功")
            else:
                print(f"错误报告发送失败: {response.status_code}")
                
        except Exception as e:
            print(f"发送错误报告时出错: {e}")
    
    def _restart_app(self):
        """重启应用"""
        try:
            # 检查是否是独立运行的CrashRpt.exe
            if os.path.basename(sys.executable) == "CrashRpt.exe":
                # 获取主应用程序路径
                main_app_path = os.path.join(os.path.dirname(sys.executable), "MonsterSirenDownloader.exe")
                if os.path.exists(main_app_path):
                    # 先关闭当前的主应用实例
                    try:
                        os.system("taskkill /f /im MonsterSirenDownloader.exe")
                    except Exception as e:
                        print(f"关闭主应用时出错: {e}")
                    # 启动主应用程序
                    subprocess.Popen([main_app_path])
                else:
                    print(f"主应用程序 {main_app_path} 不存在")
            else:
                # 重新启动当前应用
                if hasattr(sys, 'frozen'):
                    # 对于打包后的应用
                    app_name = os.path.basename(sys.executable)
                    # 先关闭当前的应用实例
                    try:
                        os.system(f"taskkill /f /im {app_name}")
                    except Exception as e:
                        print(f"关闭应用时出错: {e}")
                    # 启动新的应用实例
                    subprocess.Popen([sys.executable])
                else:
                    # 对于开发环境
                    # 启动新的应用实例
                    subprocess.Popen([sys.executable, sys.argv[0]])
            # 退出当前进程
            sys.exit(0)
        except Exception as e:
            print(f"重启应用时出错: {e}")
            # 尝试使用另一种方式重启
            try:
                subprocess.Popen([sys.executable] + sys.argv)
                sys.exit(0)
            except:
                # 重启失败，退出程序
                sys.exit(1)

def check_crash_queue(root=None):
    """检查崩溃队列，如果有崩溃信息则显示对话框
    
    应该在主线程中定期调用此方法
    """
    global crash_queue
    try:
        # 非阻塞地获取队列中的崩溃信息
        crash_info = crash_queue.get_nowait()
        # 显示崩溃报告对话框
        crash_reporter = CrashReporter()
        crash_reporter._show_crash_dialog(crash_info)
        return True
    except queue.Empty:
        return False

def setup_crash_reporter():
    """设置崩溃报告器"""
    crash_reporter = CrashReporter()
    
    # 设置全局异常处理（主线程）
    sys.excepthook = crash_reporter.capture_crash
    
    # 设置子线程异常处理
    def thread_exception_handler(args):
        """子线程异常处理"""
        crash_reporter.capture_thread_crash(args)
    
    threading.excepthook = thread_exception_handler
    
    return crash_reporter

def main():
    """独立运行崩溃报告器"""
    # 检查是否有崩溃信息传递
    if len(sys.argv) > 1:
        try:
            # 从命令行参数中获取崩溃信息
            crash_info = sys.argv[1]
            # 显示崩溃报告对话框
            crash_reporter = CrashReporter()
            crash_reporter._show_crash_dialog(crash_info)
        except Exception as e:
            print(f"运行崩溃报告器时出错: {e}")
    else:
        # 没有崩溃信息，显示默认对话框
        crash_reporter = CrashReporter()
        crash_info = '''===============================================
崩溃报告
===============================================
未提供崩溃信息

系统信息:
操作系统: Windows
Python版本: 3.13.0
应用路径: {}
当前目录: {}

异常信息:
未提供异常信息
===============================================
'''.format(crash_reporter.app_path, os.getcwd())
        crash_reporter._show_crash_dialog(crash_info)

if __name__ == "__main__":
    main()
