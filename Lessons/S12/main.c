/** @brief Polling bootloader; UART requests use stop-and-wait flow control. */
#include "bl_config.h"
#include <string.h>

static UART_HandleTypeDef s_uart_handle;
static BL_Record_t s_record;
static uint8_t s_frame[BL_FRAME_MAX];
static uint16_t s_frame_length = 0U;
static uint32_t s_download_size = 0U;
static uint32_t s_received_size = 0U;
static uint16_t s_download_crc = 0U;
static uint16_t s_next_sequence = 0U;
static uint8_t s_downloading = 0U;

static uint16_t BL_CalculateCrc(const uint8_t *p_data, uint32_t length)
{
    uint16_t crc = 0xFFFFU;
    for (uint32_t index = 0U; index < length; ++index)
    {
        crc ^= p_data[index];
        for (uint8_t bit = 0U; bit < 8U; ++bit)
        {
            crc = ((crc & 1U) != 0U) ? (uint16_t)((crc >> 1U) ^ 0xA001U)
                                     : (uint16_t)(crc >> 1U);
        }
    }
    return crc;
}

static uint8_t BL_IsWritable(uint32_t address, uint32_t length)
{
    if ((address >= BL_APP_ADDRESS) && (address <= BL_APP_ADDRESS + BL_APP_SIZE) &&
        (length <= BL_APP_ADDRESS + BL_APP_SIZE - address)) { return 1U; }
    if ((address >= BL_DOWNLOAD_ADDRESS) && (address <= BL_DOWNLOAD_ADDRESS + BL_APP_SIZE) &&
        (length <= BL_DOWNLOAD_ADDRESS + BL_APP_SIZE - address)) { return 1U; }
    return ((address >= BL_FLAG_ADDRESS) && (address <= BL_FLAG_ADDRESS + BL_PAGE_SIZE) &&
            (length <= BL_FLAG_ADDRESS + BL_PAGE_SIZE - address)) ? 1U : 0U;
}

static uint8_t BL_ErasePages(uint32_t address, uint32_t pages)
{
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_error = 0U;
    HAL_StatusTypeDef status;
    HAL_StatusTypeDef lock_status;

    if ((pages == 0U) || (pages > BL_APP_SIZE / BL_PAGE_SIZE) ||
        ((address % BL_PAGE_SIZE) != 0U) ||
        (BL_IsWritable(address, pages * BL_PAGE_SIZE) == 0U)) { return 0U; }
    if (HAL_FLASH_Unlock() != HAL_OK) { return 0U; }
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = address;
    erase.NbPages = pages;
    status = HAL_FLASHEx_Erase(&erase, &page_error);
    lock_status = HAL_FLASH_Lock();
    return ((status == HAL_OK) && (lock_status == HAL_OK)) ? 1U : 0U;
}

static uint8_t BL_ProgramBytes(uint32_t address, const uint8_t *p_data, uint32_t length)
{
    HAL_StatusTypeDef status = HAL_OK;
    HAL_StatusTypeDef lock_status;

    if ((p_data == NULL) || ((address & 1U) != 0U) || ((length & 1U) != 0U) ||
        (BL_IsWritable(address, length) == 0U)) { return 0U; }
    if (HAL_FLASH_Unlock() != HAL_OK) { return 0U; }
    for (uint32_t offset = 0U; offset < length; offset += 2U)
    {
        uint16_t halfword = (uint16_t)(p_data[offset] | ((uint16_t)p_data[offset + 1U] << 8U));
        status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, address + offset, halfword);
        if (status != HAL_OK) { break; }
    }
    lock_status = HAL_FLASH_Lock();
    return ((status == HAL_OK) && (lock_status == HAL_OK)) ? 1U : 0U;
}

static void BL_LoadRecord(void)
{
    memcpy(&s_record, (const void *)BL_FLAG_ADDRESS, sizeof(s_record));
    if ((s_record.magic != BL_RECORD_MAGIC) ||
        (s_record.record_crc != BL_CalculateCrc((const uint8_t *)&s_record, 12U)) ||
        ((s_record.state != BL_STATE_NORMAL) && (s_record.state != BL_STATE_PENDING)))
    {
        memset(&s_record, 0, sizeof(s_record));
    }
}

static uint8_t BL_SaveRecord(uint16_t state, uint32_t size, uint16_t crc)
{
    BL_Record_t record = {0};

    record.magic = BL_RECORD_MAGIC;
    record.image_size = size;
    record.image_crc = crc;
    record.state = state;
    record.record_crc = BL_CalculateCrc((const uint8_t *)&record, 12U);
    if ((BL_ErasePages(BL_FLAG_ADDRESS, 1U) == 0U) ||
        (BL_ProgramBytes(BL_FLAG_ADDRESS, (const uint8_t *)&record, sizeof(record)) == 0U) ||
        (memcmp((const void *)BL_FLAG_ADDRESS, &record, sizeof(record)) != 0)) { return 0U; }
    s_record = record;
    return 1U;
}

static uint8_t BL_HasValidVectors(uint32_t image_address, uint32_t image_size)
{
    uint32_t stack_pointer = *(const uint32_t *)image_address;
    uint32_t reset_vector = *(const uint32_t *)(image_address + 4U);
    uint32_t reset_address = reset_vector & ~1UL;

    return ((image_size >= 8U) && (stack_pointer > 0x20000000UL) &&
            (stack_pointer <= 0x20010000UL) && ((stack_pointer & 7U) == 0U) &&
            ((reset_vector & 1U) != 0U) && (reset_address >= BL_APP_ADDRESS) &&
            (reset_address < BL_APP_ADDRESS + image_size)) ? 1U : 0U;
}

static uint8_t BL_VerifyImage(uint32_t address, uint32_t size, uint16_t crc)
{
    if (((address != BL_APP_ADDRESS) && (address != BL_DOWNLOAD_ADDRESS)) ||
        (size < 8U) || (size > BL_APP_SIZE) || ((size & 1U) != 0U)) { return 0U; }
    return ((BL_HasValidVectors(address, size) != 0U) &&
            (BL_CalculateCrc((const uint8_t *)address, size) == crc)) ? 1U : 0U;
}

static uint8_t BL_InstallPendingImage(void)
{
    uint32_t size = s_record.image_size;
    uint16_t crc = s_record.image_crc;
    uint32_t pages = (size + BL_PAGE_SIZE - 1U) / BL_PAGE_SIZE;

    if ((s_record.state != BL_STATE_PENDING) ||
        (BL_VerifyImage(BL_DOWNLOAD_ADDRESS, size, crc) == 0U)) { return 0U; }
    /* Keep PENDING durable until the entire App copy and verification succeed. */
    if ((BL_ErasePages(BL_APP_ADDRESS, pages) == 0U) ||
        (BL_ProgramBytes(BL_APP_ADDRESS, (const uint8_t *)BL_DOWNLOAD_ADDRESS, size) == 0U) ||
        (BL_VerifyImage(BL_APP_ADDRESS, size, crc) == 0U)) { return 0U; }
    return BL_SaveRecord(BL_STATE_NORMAL, size, crc);
}

__attribute__((naked, noreturn))
static void BL_BranchToApp(uint32_t stack_pointer __attribute__((unused)),
                           uint32_t reset_address __attribute__((unused)))
{
    __asm volatile("msr msp, r0\n"
                   "bx r1\n");
}

static void BL_TryJumpToApp(void)
{
    uint32_t stack_pointer;
    uint32_t reset_vector;

    if ((s_downloading != 0U) || (s_record.state != BL_STATE_NORMAL) ||
        (BL_VerifyImage(BL_APP_ADDRESS, s_record.image_size, s_record.image_crc) == 0U)) { return; }
    stack_pointer = *(const uint32_t *)BL_APP_ADDRESS;
    reset_vector = *(const uint32_t *)(BL_APP_ADDRESS + 4U);
    (void)HAL_UART_DeInit(&s_uart_handle);
    __disable_irq();
    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL = 0U;
    for (uint32_t bank = 0U; bank < 8U; ++bank)
    {
        NVIC->ICER[bank] = 0xFFFFFFFFUL;
        NVIC->ICPR[bank] = 0xFFFFFFFFUL;
    }
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
    SCB->VTOR = BL_APP_ADDRESS;
    __set_BASEPRI(0U);
    __set_FAULTMASK(0U);
    __set_CONTROL(0U);
    __DSB();
    __ISB();
    /* The App enables IRQs explicitly at main entry after its startup/VTOR setup. */
    BL_BranchToApp(stack_pointer, reset_vector);
}

static void BL_SendFrame(uint8_t command, const uint8_t *p_data, uint8_t length)
{
    uint8_t response[16];
    uint16_t crc;
    if (length > sizeof(response) - 5U) { Error_Handler(); }
    response[0] = BL_HEAD;
    response[1] = command;
    response[2] = length;
    if (length != 0U) { memcpy(&response[3], p_data, length); }
    crc = BL_CalculateCrc(&response[1], (uint32_t)length + 2U);
    response[3U + length] = (uint8_t)crc;
    response[4U + length] = (uint8_t)(crc >> 8U);
    if (HAL_UART_Transmit(&s_uart_handle, response, (uint16_t)(length + 5U), 1000U) != HAL_OK)
    {
        Error_Handler();
    }
}

/** @return One for a recognized, CRC-valid request, zero for a rejected frame. */
static uint8_t BL_ProcessFrame(void)
{
    uint8_t command = s_frame[1];
    uint8_t length = s_frame[2];
    uint8_t status = 1U;
    uint8_t reset_requested = 0U;
    uint8_t jump_requested = 0U;
    uint16_t received_crc = (uint16_t)(s_frame[3U + length] |
                                      ((uint16_t)s_frame[4U + length] << 8U));

    if (BL_CalculateCrc(&s_frame[1], (uint32_t)length + 2U) != received_crc) { return 0U; }
    if ((command == BL_CMD_QUERY) && (length == 0U))
    {
        uint8_t info[11] = {0};
        uint32_t size = (s_downloading != 0U) ? s_download_size : s_record.image_size;
        uint16_t crc = (s_downloading != 0U) ? s_download_crc : s_record.image_crc;
        info[0] = (s_downloading != 0U) ? BL_STATE_DOWNLOAD : (uint8_t)s_record.state;
        for (uint8_t index = 0U; index < 4U; ++index) { info[1U + index] = (uint8_t)(size >> (index * 8U)); }
        info[5] = (uint8_t)crc; info[6] = (uint8_t)(crc >> 8U);
        if (s_record.state == BL_STATE_NORMAL)
        {
            info[7] = (uint8_t)s_record.image_crc;
            info[8] = (uint8_t)(s_record.image_crc >> 8U);
        }
        info[9] = (uint8_t)BL_VERSION; info[10] = (uint8_t)(BL_VERSION >> 8U);
        BL_SendFrame(BL_CMD_STATUS, info, sizeof(info));
        return 1U;
    }
    if ((command == BL_CMD_START) && (length == 6U) && (s_downloading == 0U))
    {
        uint32_t size = (uint32_t)s_frame[3] | ((uint32_t)s_frame[4] << 8U) |
                        ((uint32_t)s_frame[5] << 16U) | ((uint32_t)s_frame[6] << 24U);
        if ((size >= 8U) && (size <= BL_APP_SIZE) && ((size & 1U) == 0U) &&
            (BL_ErasePages(BL_DOWNLOAD_ADDRESS, (size + BL_PAGE_SIZE - 1U) / BL_PAGE_SIZE) != 0U))
        {
            s_download_size = size;
            s_download_crc = (uint16_t)(s_frame[7] | ((uint16_t)s_frame[8] << 8U));
            s_received_size = 0U;
            s_next_sequence = 0U;
            s_downloading = 1U;
            status = 0U;
        }
    }
    else if ((command == BL_CMD_DATA) && (length >= 4U) && (s_downloading != 0U))
    {
        uint16_t sequence = (uint16_t)(s_frame[3] | ((uint16_t)s_frame[4] << 8U));
        uint32_t payload_length = (uint32_t)length - 2U;
        if ((sequence == s_next_sequence) && ((payload_length & 1U) == 0U) &&
            (payload_length <= s_download_size - s_received_size) &&
            (BL_ProgramBytes(BL_DOWNLOAD_ADDRESS + s_received_size, &s_frame[5], payload_length) != 0U))
        {
            s_received_size += payload_length;
            ++s_next_sequence;
            status = 0U;
        }
    }
    else if ((command == BL_CMD_END) && (length == 0U) && (s_downloading != 0U))
    {
        if ((s_received_size == s_download_size) &&
            (BL_VerifyImage(BL_DOWNLOAD_ADDRESS, s_download_size, s_download_crc) != 0U) &&
            (BL_SaveRecord(BL_STATE_PENDING, s_download_size, s_download_crc) != 0U))
        {
            status = 0U;
            reset_requested = 1U;
        }
        s_downloading = 0U;
    }
    else if ((command == BL_CMD_JUMP) && (length == 0U) && (s_downloading == 0U) &&
             (s_record.state == BL_STATE_NORMAL) &&
             (BL_VerifyImage(BL_APP_ADDRESS, s_record.image_size, s_record.image_crc) != 0U))
    {
        status = 0U;
        jump_requested = 1U;
    }
    BL_SendFrame((status == 0U) ? BL_CMD_ACK : BL_CMD_NACK, &status, 1U);
    if (reset_requested != 0U) { NVIC_SystemReset(); }
    if (jump_requested != 0U) { BL_TryJumpToApp(); }
    return 1U;
}

static void BL_InitClock(void)
{
    RCC_OscInitTypeDef oscillator = {0};
    RCC_ClkInitTypeDef clock = {0};
    oscillator.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    oscillator.HSEState = RCC_HSE_ON;
    oscillator.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
    oscillator.HSIState = RCC_HSI_ON;
    oscillator.PLL.PLLState = RCC_PLL_ON;
    oscillator.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    oscillator.PLL.PLLMUL = RCC_PLL_MUL9;
    if (HAL_RCC_OscConfig(&oscillator) != HAL_OK) { Error_Handler(); }
    clock.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clock.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clock.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clock.APB1CLKDivider = RCC_HCLK_DIV2;
    clock.APB2CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clock, FLASH_LATENCY_2) != HAL_OK) { Error_Handler(); }
}

void HAL_UART_MspInit(UART_HandleTypeDef *p_uart)
{
    GPIO_InitTypeDef gpio = {0};
    if (p_uart->Instance != USART1) { return; }
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    gpio.Pin = GPIO_PIN_9;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);
}

void SysTick_Handler(void) { HAL_IncTick(); }

void Error_Handler(void)
{
    __disable_irq();
    for (;;) { }
}

int main(void)
{
    uint32_t last_activity_tick;
    HAL_Init();
    BL_InitClock();
    s_uart_handle.Instance = USART1;
    s_uart_handle.Init.BaudRate = 115200U;
    s_uart_handle.Init.WordLength = UART_WORDLENGTH_8B;
    s_uart_handle.Init.StopBits = UART_STOPBITS_1;
    s_uart_handle.Init.Parity = UART_PARITY_NONE;
    s_uart_handle.Init.Mode = UART_MODE_TX_RX;
    s_uart_handle.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    s_uart_handle.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&s_uart_handle) != HAL_OK) { Error_Handler(); }
    BL_LoadRecord();
    if (s_record.state == BL_STATE_PENDING) { (void)BL_InstallPendingImage(); }
    last_activity_tick = HAL_GetTick();

    for (;;)
    {
        uint8_t value;
        uint32_t timeout_ms = (s_downloading != 0U) ? 2000U : 3000U;
        if (HAL_UART_Receive(&s_uart_handle, &value, 1U, 1U) == HAL_OK)
        {
            if ((s_frame_length == 0U) && (value != BL_HEAD)) { continue; }
            s_frame[s_frame_length++] = value;
            if ((s_frame_length == 3U) && (s_frame[2] > BL_PAYLOAD_MAX + 2U))
            {
                s_frame_length = 0U;
            }
            else if ((s_frame_length >= 3U) && (s_frame_length == (uint16_t)(s_frame[2] + 5U)))
            {
                if (BL_ProcessFrame() != 0U) { last_activity_tick = HAL_GetTick(); }
                s_frame_length = 0U;
            }
        }
        if ((uint32_t)(HAL_GetTick() - last_activity_tick) >= timeout_ms)
        {
            s_downloading = 0U;
            s_frame_length = 0U;
            BL_TryJumpToApp();
            last_activity_tick = HAL_GetTick();
        }
    }
}
