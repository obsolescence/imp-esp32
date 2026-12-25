# The H316 SIMH devices + the ESP32 platform seam (see ../include/platform.h)

set(SIMH_SRCS
    "src/sched.c"
    "src/console.c"
    "src/util.c"
    "src/stubs.c"
    "src/link.c"
    "src/h316_cpu.c"
    "src/h316_sys.c"
    "src/h316_rtc.c"
    "src/h316_imp.c"
    "src/h316_mi.c"
    "src/h316_hi.c"
    "src/h316_stddev.c"
    "src/h316_udp.c"
    "src/h316_dp.c"
    "src/h316_fhd.c"
    "src/h316_lp.c"
)

idf_component_register(SRCS ${SIMH_SRCS}
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_timer lwip)

# the IMP device code (h316_mi.c, h316_hi.c, h316_sys.c's sim_devices) is
# behind VM_IMPTIP in the imp repo's makefile
target_compile_definitions(${COMPONENT_LIB} PRIVATE VM_IMPTIP)

# the vendored SIMH sources are 1970s-style 'C' (and 1970s warning cleanup);
# do not let warnings be errors
target_compile_options(${COMPONENT_LIB} PRIVATE
    -O3
    -Wno-error
    -Wno-error=missing-field-initializers
    -Wno-error=implicit-fallthrough
    -Wno-error=format
    -Wno-error=parentheses
    -Wno-missing-field-initializers
    -Wno-format)
