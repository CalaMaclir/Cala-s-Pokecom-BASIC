#pragma once
#include "hardware/spi.h"
#include "../../runtime_stubs/pico/stdlib.h"
constexpr int GPIO_FUNC_SPI=0,GPIO_OUT=1;
inline void gpio_init(uint){}
inline void gpio_put(uint pin,bool value) {
    if(pin==13) popup_display_test::cs=value;
    if(pin==14) popup_display_test::dc=value;
}
inline void gpio_set_dir(uint,bool){}
inline void gpio_set_function(uint,int){}
inline void gpio_set_input_hysteresis_enabled(uint,bool){}
