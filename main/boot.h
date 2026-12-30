static void init_board(void) {
    gpio_config_t inputs={.pin_bit_mask=(1ULL<<GDO0)|(1ULL<<GDO2)|(1ULL<<MISO),
                          .mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&inputs));
    gpio_config_t outputs={.pin_bit_mask=(1ULL<<CS)|(1ULL<<CLK)|(1ULL<<MOSI),.mode=GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&outputs));
    gpio_set_level(CS,1); gpio_set_level(CLK,1); gpio_set_level(MOSI,0);
    esp_rom_delay_us(100);
    gpio_set_level(CS,0); esp_rom_delay_us(50);
    gpio_set_level(CS,1); esp_rom_delay_us(60);
    spi_bus_config_t bus={.mosi_io_num=MOSI,.miso_io_num=MISO,.sclk_io_num=CLK,
                          .quadwp_io_num=-1,.quadhd_io_num=-1};
    spi_device_interface_config_t cfg={.clock_speed_hz=1000000,.mode=0,.spics_io_num=-1,.queue_size=1};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_DISABLED));
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST,&cfg,&dev));
    ESP_ERROR_CHECK(gpio_pullup_en(MISO));
    if(!radio_init(433920,0,0x12)||!state(1)){puts("CC1101 setup failed");abort();}
    gpio_set_direction(9,GPIO_MODE_INPUT);
    gpio_pullup_en(9);
    const rmt_tx_channel_config_t rmt_cfg={.gpio_num=GDO0,.clk_src=RMT_CLK_SRC_DEFAULT,
        .resolution_hz=1000000,.mem_block_symbols=96,.trans_queue_depth=1};
    const rmt_copy_encoder_config_t enc={};
    ESP_ERROR_CHECK(rmt_new_tx_channel(&rmt_cfg,&tx));
    ESP_ERROR_CHECK(rmt_new_copy_encoder(&enc,&encoder));
    ESP_ERROR_CHECK(rmt_enable(tx));
}
