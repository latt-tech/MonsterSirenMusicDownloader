#!/usr/bin/env python3
# 测试崩溃报告器

import sys
import traceback

# 导入崩溃报告器
from crash_reporter import CrashReporter

# 手动测试崩溃报告器
def test_crash():
    print("测试崩溃报告器...")
    print("将在3秒后模拟崩溃...")
    import time
    time.sleep(3)
    
    # 手动触发崩溃并捕获
    try:
        1 / 0
    except Exception as e:
        print(f"捕获到异常: {e}")
        # 手动调用崩溃报告器
        crash_reporter = CrashReporter()
        crash_reporter.capture_crash(*sys.exc_info())

if __name__ == "__main__":
    test_crash()