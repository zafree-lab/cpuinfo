# clog

ไลบรารี logging ภาษา C11 น้ำหนักเบา (zero-dependency) พร้อม C++17 RAII wrapper ออกแบบสำหรับเกมเอ็นจิ้นและโปรเจ็ค C/C++ (แยกออกมาพัฒนาต่อแบบ standalone จาก `pytorch/cpuinfo`)

## ฟีเจอร์หลัก (v2.1.0)
- **Zero-dependency Pure C11 + C++17 Wrapper**: `include/clog.h`, `include/clog.hpp`, `src/clog.c` รองรับทั้ง Static และ Shared library (`CLOG_BUILD_SHARED`)
- **Multi-Sink & Built-in Rotating File Sink**: เพิ่ม sink ได้หลายตัวพร้อมกรอง level แยกต่อ sink (`clog_add_sink`) และมี file sink พร้อมหมุนไฟล์อัตโนมัติ (`clog_add_file_sink`)
- **Per-Module Log Level**: ตั้งระดับ log แยกตามชื่อโมดูลได้ (`clog_set_module_level("Vulkan", CLOG_DEBUG)`)
- **Game-Loop Anti-Spam**: Macro thread-safe สำหรับ loop 60–240 FPS (`CLOG_ONCE`, `CLOG_EVERY_N`, `CLOG_THROTTLE_MS`)
- **Thread ID, Timestamp, Source Location & ANSI Color**: `CLOG_FLAG_TIMESTAMP`, `CLOG_FLAG_THREAD_ID`, `CLOG_FLAG_SOURCE_LOC`, `CLOG_FLAG_COLOR`, `CLOG_FLAG_WIN_DEBUG` และ `CLOG_INFO_LOC` / `CLOG_ERROR_LOC` (ปิด path ตอน Release ด้วย `-DCLOG_STRIP_SOURCE_LOC`)
- **Custom Fatal Handler**: ดักก่อน `abort()` เพื่อ flush ไฟล์หรือเขียน crash dump (`clog_set_fatal_handler`, `clog_trigger_fatal`)
- **Backward Compatible 100%**: รองรับ `CLOG_DEFINE_LOG_*` และ `clog_vlog_*` เดิมทั้งหมด

## Build & Test (CMake)
```bash
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

### CMake Options
| Option | Default | คำอธิบาย |
|---|---|---|
| `CLOG_BUILD_SHARED` | `OFF` | Build เป็น Shared library (DLL / `.so`) |
| `CLOG_BUILD_TESTS` | `ON` | Build ชุดเทส C11 (`test_clog`) และ C++17 (`test_clog_cpp`) |
| `CLOG_LOG_TO_STDIO` | `ON` (`OFF` บน Android) | เปิดส่งออก stdout/stderr เป็นค่าเริ่มต้น |

## ตัวอย่างการใช้งาน

### C11
```c
#include <clog.h>

int main(void) {
    clog_set_level(CLOG_INFO);
    clog_set_module_level("Renderer", CLOG_DEBUG);
    clog_set_flags(CLOG_FLAG_TIMESTAMP | CLOG_FLAG_THREAD_ID | CLOG_FLAG_SOURCE_LOC | CLOG_FLAG_COLOR);
    clog_add_file_sink("engine.log", CLOG_DEBUG, 5 * 1024 * 1024, 3);

    CLOG_INFO_LOC("Engine", "Started v%d.%d", 1, 0);
    CLOG_ONCE(CLOG_WARNING, "Renderer", "Fallback shader path active");
    CLOG_THROTTLE_MS(1000, CLOG_DEBUG, "Renderer", "Frame time spike");
    return 0;
}
```

### C++17 (`clog.hpp`)
```cpp
#include <clog.hpp>

int main() {
    clog::ScopedFileSink file("engine.log", CLOG_INFO, 5 * 1024 * 1024, 3);
    clog::ScopedSink uiSink([](clog::Level lvl, std::string_view mod, std::string_view msg) {
        // ส่งเข้า Console UI ของเอ็นจิ้น
    }, CLOG_WARNING);

    clog::ScopedModuleLevel dbg("Vulkan", CLOG_DEBUG);
    CLOG_DEBUG_LOC("Vulkan", "Pipeline cache loaded");
}
```
