#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_error.h"
#include "app_usbd.h"
#include "app_usbd_cdc_acm.h"
#include "nrf_log.h"
#include "nrfx_usbd.h"

#include "cli_ctrl.h"
#include "color.h"
#include "color_picker.h"
#include "color_storage.h"

#define CLI_CTRL_COMM_INTERFACE  ESTC_USB_CLI_CDC_ACM_COMM_INTERFACE
#define CLI_CTRL_DATA_INTERFACE  ESTC_USB_CLI_CDC_ACM_DATA_INTERFACE
#define CLI_CTRL_COMM_EPIN       NRFX_USBD_EPIN(ESTC_USB_CLI_CDC_ACM_COMM_EPIN)
#define CLI_CTRL_DATA_EPIN       NRFX_USBD_EPIN(ESTC_USB_CLI_CDC_ACM_DATA_EPIN)
#define CLI_CTRL_DATA_EPOUT      NRFX_USBD_EPOUT(ESTC_USB_CLI_CDC_ACM_DATA_EPOUT)

#define CLI_CTRL_CMD_RGB   "RGB"
#define CLI_CTRL_CMD_HSV   "HSV"
#define CLI_CTRL_CMD_ADD_RGB_COLOR  "add_rgb_color"
#define CLI_CTRL_CMD_ADD_HSV_COLOR  "add_hsv_color"
#define CLI_CTRL_CMD_ADD_CURRENT_COLOR "add_current_color"
#define CLI_CTRL_CMD_DEL_COLOR      "del_color"
#define CLI_CTRL_CMD_APPLY_COLOR    "apply_color"
#define CLI_CTRL_CMD_LIST_COLORS    "list_colors"
#define CLI_CTRL_CMD_HELP  "help"

#define CLI_CTRL_MSG_UNKNOWN  "Unknown command"
#define CLI_CTRL_MSG_HELP     "Commands:\r\n" \
                             "  RGB <r> <g> <b>  Set color by RGB values (0-255)\r\n" \
                             "  HSV <h> <s> <v>  Set color by HSV values (h 0-360, s/v 0-100)\r\n" \
                             "  add_rgb_color <r> <g> <b> <name>  Save an RGB color\r\n" \
                             "  add_hsv_color <h> <s> <v> <name>  Save an HSV color\r\n" \
                             "  add_current_color <name>  Save the current color\r\n" \
                             "  del_color <name>  Delete a saved color\r\n" \
                             "  apply_color <name>  Apply a saved color\r\n" \
                             "  list_colors  List saved colors\r\n" \
                             "  help             Show this list\r\n"

#define CLI_CTRL_LINE_END     "\r\n"

static char     m_rx_char;
static char     m_line_buffer[CLI_CTRL_LINE_BUFFER_SIZE];
static uint16_t m_line_length;
static uint16_t m_line_overflow_length;
static bool     m_line_overflow;
static bool     m_line_ended_by_cr;
static bool     m_port_opened;

static char     m_tx_buffer[CLI_CTRL_TX_BUFFER_SIZE];
static char     m_tx_queue[CLI_CTRL_TX_BUFFER_SIZE];
static size_t   m_tx_queue_length;
static bool     m_tx_busy;

static void cli_ctrl_ev_handler(app_usbd_class_inst_t const * p_inst,
                                app_usbd_cdc_acm_user_event_t event);

APP_USBD_CDC_ACM_GLOBAL_DEF(m_cli_cdc_acm,
                            cli_ctrl_ev_handler,
                            CLI_CTRL_COMM_INTERFACE,
                            CLI_CTRL_DATA_INTERFACE,
                            CLI_CTRL_COMM_EPIN,
                            CLI_CTRL_DATA_EPIN,
                            CLI_CTRL_DATA_EPOUT,
                            APP_USBD_CDC_COMM_PROTOCOL_AT_V250);

static void cli_tx_append(const char * p_data, size_t length)
{
    if ((m_tx_queue_length + length) > sizeof(m_tx_queue))
    {
        length = sizeof(m_tx_queue) - m_tx_queue_length;
    }

    memcpy(&m_tx_queue[m_tx_queue_length], p_data, length);
    m_tx_queue_length += length;
}

static void cli_tx_append_text(const char * p_text)
{
    cli_tx_append(p_text, strlen(p_text));
}

static void cli_tx_format(const char * p_format, ...)
{
    char buffer[CLI_CTRL_TX_BUFFER_SIZE];
    va_list args;

    va_start(args, p_format);
    int length = vsnprintf(buffer, sizeof(buffer), p_format, args);
    va_end(args);

    if ((length > 0) && ((size_t)length < sizeof(buffer)))
    {
        cli_tx_append(buffer, (size_t)length);
    }
}

static void cli_tx_pump(void)
{
    if (m_tx_busy || (m_tx_queue_length == 0))
    {
        return;
    }

    memcpy(m_tx_buffer, m_tx_queue, m_tx_queue_length);
    size_t length = m_tx_queue_length;
    m_tx_queue_length = 0;

    ret_code_t ret = app_usbd_cdc_acm_write(&m_cli_cdc_acm, m_tx_buffer, length);
    if (ret == NRF_SUCCESS)
    {
        m_tx_busy = true;
    }
    else
    {
        NRF_LOG_ERROR("CLI write failed: %d", ret);
    }
}

static void cli_unknown_command(void)
{
    cli_tx_append_text(CLI_CTRL_MSG_UNKNOWN);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static bool cli_parse_value(const char ** p_str, uint32_t max_value, uint32_t * p_value)
{
    const char * p = *p_str;
    uint32_t value = 0;
    bool digit_found = false;

    while ((*p == ' ') || (*p == '\t'))
    {
        p++;
    }

    while ((*p >= '0') && (*p <= '9'))
    {
        value = (value * 10U) + (uint32_t)(*p - '0');
        if (value > max_value)
        {
            return false;
        }
        digit_found = true;
        p++;
    }

    if (!digit_found)
    {
        return false;
    }

    *p_str = p;
    *p_value = value;

    return true;
}

static bool cli_match_command(const char ** p_str, const char * p_command)
{
    size_t length = strlen(p_command);

    if (strncmp(*p_str, p_command, length) != 0)
    {
        return false;
    }

    if (((*p_str)[length] != ' ') && ((*p_str)[length] != '\0'))
    {
        return false;
    }

    *p_str += length;

    return true;
}

static bool cli_args_finished(const char * p_str)
{
    while ((*p_str == ' ') || (*p_str == '\t'))
    {
        p_str++;
    }

    return (*p_str == '\0');
}

static bool cli_parse_name(const char ** p_str, char * p_name)
{
    const char * p = *p_str;
    size_t length = 0;

    while ((*p == ' ') || (*p == '\t'))
    {
        p++;
    }

    while ((*p != ' ') && (*p != '\t') && (*p != '\0'))
    {
        if (length >= (COLOR_STORAGE_NAME_SIZE - 1))
        {
            return false;
        }

        p_name[length++] = *p++;
    }

    if (length == 0)
    {
        return false;
    }

    p_name[length] = '\0';
    *p_str = p;
    return true;
}

static void cli_handle_rgb(const char * p_args)
{
    uint32_t red;
    uint32_t green;
    uint32_t blue;

    // The parsing steps are kept separate: the order of evaluation of the
    // operands of a logical operator is not defined.
    if (!cli_parse_value(&p_args, RGB_MAX, &red))
    {
        cli_unknown_command();
        return;
    }

    if (!cli_parse_value(&p_args, RGB_MAX, &green))
    {
        cli_unknown_command();
        return;
    }

    if (!cli_parse_value(&p_args, RGB_MAX, &blue))
    {
        cli_unknown_command();
        return;
    }

    if (!cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    rgb_t rgb = { .r = (uint8_t)red, .g = (uint8_t)green, .b = (uint8_t)blue };

    color_picker_set_rgb(rgb);

    NRF_LOG_INFO("CLI: RGB %u %u %u", red, green, blue);

    cli_tx_format("Color set to R=%u G=%u B=%u", red, green, blue);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static void cli_handle_hsv(const char * p_args)
{
    uint32_t hue;
    uint32_t saturation;
    uint32_t brightness;

    if (!cli_parse_value(&p_args, HUE_MAX, &hue))
    {
        cli_unknown_command();
        return;
    }

    if (!cli_parse_value(&p_args, SATURATION_MAX, &saturation))
    {
        cli_unknown_command();
        return;
    }

    if (!cli_parse_value(&p_args, BRIGHTNESS_MAX, &brightness))
    {
        cli_unknown_command();
        return;
    }

    if (!cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    hsv_t hsv = { .h = (uint16_t)hue, .s = (uint8_t)saturation, .v = (uint8_t)brightness };

    color_picker_set_hsv(hsv);

    NRF_LOG_INFO("CLI: HSV %u %u %u", hue, saturation, brightness);

    cli_tx_format("Color set to H=%u S=%u V=%u", hue, saturation, brightness);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static void cli_handle_add_rgb_color(const char * p_args)
{
    uint32_t red;
    uint32_t green;
    uint32_t blue;
    char name[COLOR_STORAGE_NAME_SIZE];

    if (!cli_parse_value(&p_args, RGB_MAX, &red) ||
        !cli_parse_value(&p_args, RGB_MAX, &green) ||
        !cli_parse_value(&p_args, RGB_MAX, &blue) ||
        !cli_parse_name(&p_args, name) ||
        !cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    rgb_t rgb = { .r = (uint8_t)red, .g = (uint8_t)green, .b = (uint8_t)blue };
    hsv_t hsv = color_rgb_to_hsv(rgb);

    if (!color_storage_add(name, hsv))
    {
        cli_tx_append_text("Unable to save color");
        cli_tx_append_text(CLI_CTRL_LINE_END);
        return;
    }

    cli_tx_format("Saved color %s", name);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static void cli_handle_add_hsv_color(const char * p_args)
{
    uint32_t hue;
    uint32_t saturation;
    uint32_t brightness;
    char name[COLOR_STORAGE_NAME_SIZE];

    if (!cli_parse_value(&p_args, HUE_MAX, &hue) ||
        !cli_parse_value(&p_args, SATURATION_MAX, &saturation) ||
        !cli_parse_value(&p_args, BRIGHTNESS_MAX, &brightness) ||
        !cli_parse_name(&p_args, name) ||
        !cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    hsv_t hsv = { .h = (uint16_t)hue, .s = (uint8_t)saturation, .v = (uint8_t)brightness };

    if (!color_storage_add(name, hsv))
    {
        cli_tx_append_text("Unable to save color");
        cli_tx_append_text(CLI_CTRL_LINE_END);
        return;
    }

    cli_tx_format("Saved color %s", name);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static void cli_handle_add_current_color(const char * p_args)
{
    char name[COLOR_STORAGE_NAME_SIZE];

    if (!cli_parse_name(&p_args, name) || !cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    if (!color_storage_add(name, color_picker_hsv()))
    {
        cli_tx_append_text("Unable to save color");
        cli_tx_append_text(CLI_CTRL_LINE_END);
        return;
    }

    cli_tx_format("Saved current color as %s", name);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static void cli_handle_del_color(const char * p_args)
{
    char name[COLOR_STORAGE_NAME_SIZE];

    if (!cli_parse_name(&p_args, name) || !cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    if (!color_storage_remove(name))
    {
        cli_tx_append_text("Color not found");
        cli_tx_append_text(CLI_CTRL_LINE_END);
        return;
    }

    cli_tx_format("Deleted color %s", name);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static void cli_handle_apply_color(const char * p_args)
{
    char name[COLOR_STORAGE_NAME_SIZE];

    if (!cli_parse_name(&p_args, name) || !cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    hsv_t hsv;
    if (!color_storage_find(name, &hsv))
    {
        cli_tx_append_text("Color not found");
        cli_tx_append_text(CLI_CTRL_LINE_END);
        return;
    }

    color_picker_set_hsv(hsv);
    cli_tx_format("Applied color %s", name);
    cli_tx_append_text(CLI_CTRL_LINE_END);
}

static void cli_handle_list_colors(const char * p_args)
{
    if (!cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    uint8_t count = color_storage_count();
    if (count == 0)
    {
        cli_tx_append_text("No saved colors");
        cli_tx_append_text(CLI_CTRL_LINE_END);
        return;
    }

    cli_tx_append_text("Saved colors:\r\n");
    for (uint8_t i = 0; i < count; i++)
    {
        char name[COLOR_STORAGE_NAME_SIZE];
        hsv_t hsv;

        if (color_storage_get(i, name, sizeof(name), &hsv))
        {
            cli_tx_format("  %s H=%u S=%u V=%u", name, hsv.h, hsv.s, hsv.v);
            cli_tx_append_text(CLI_CTRL_LINE_END);
        }
    }
}

static void cli_handle_help(const char * p_args)
{
    if (!cli_args_finished(p_args))
    {
        cli_unknown_command();
        return;
    }

    cli_tx_append_text(CLI_CTRL_MSG_HELP);
}

static void cli_handle_line(void)
{
    const char * p_args = m_line_buffer;

    while ((*p_args == ' ') || (*p_args == '\t'))
    {
        p_args++;
    }

    if (*p_args == '\0')
    {
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_RGB))
    {
        cli_handle_rgb(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_HSV))
    {
        cli_handle_hsv(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_ADD_RGB_COLOR))
    {
        cli_handle_add_rgb_color(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_ADD_HSV_COLOR))
    {
        cli_handle_add_hsv_color(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_ADD_CURRENT_COLOR))
    {
        cli_handle_add_current_color(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_DEL_COLOR))
    {
        cli_handle_del_color(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_APPLY_COLOR))
    {
        cli_handle_apply_color(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_LIST_COLORS))
    {
        cli_handle_list_colors(p_args);
        return;
    }

    if (cli_match_command(&p_args, CLI_CTRL_CMD_HELP))
    {
        cli_handle_help(p_args);
        return;
    }

    cli_unknown_command();
}

static void cli_line_reset(void)
{
    m_line_length      = 0;
    m_line_overflow_length = 0;
    m_line_overflow    = false;
    m_line_buffer[0]   = '\0';
}

static void cli_line_finish(void)
{
    m_line_buffer[m_line_length] = '\0';

    if (m_line_overflow)
    {
        cli_unknown_command();
    }
    else
    {
        cli_handle_line();
    }

    cli_line_reset();
}

static void cli_rx_process(const char * p_data, size_t length)
{
    for (size_t i = 0; i < length; i++)
    {
        char c = p_data[i];

        if (c == '\n')
        {
            if (m_line_ended_by_cr)
            {
                m_line_ended_by_cr = false;
                continue;
            }

            cli_tx_append("\n", 1);
            cli_line_finish();
        }
        else if (c == '\r')
        {
            m_line_ended_by_cr = true;
            cli_tx_append("\r\n", 2);
            cli_line_finish();
        }
        else if ((c == '\b') || (c == 0x7F))
        {
            if (m_line_overflow_length > 0)
            {
                m_line_overflow_length--;
                m_line_overflow = (m_line_overflow_length > 0);
                cli_tx_append("\b \b", 3);
            }
            else if (m_line_length > 0)
            {
                m_line_length--;
                m_line_buffer[m_line_length] = '\0';
                cli_tx_append("\b \b", 3);
            }
        }
        else
        {
            m_line_ended_by_cr = false;
            cli_tx_append(&c, 1);

            if (m_line_length < (CLI_CTRL_LINE_BUFFER_SIZE - 1))
            {
                m_line_buffer[m_line_length++] = c;
            }
            else
            {
                m_line_overflow = true;
                if (m_line_overflow_length < UINT16_MAX)
                {
                    m_line_overflow_length++;
                }
            }
        }
    }
}

static void cli_rx_poll(void)
{
    if (!m_port_opened)
    {
        return;
    }

    while (true)
    {
        // The class copies the first received byte into the user buffer before
        // raising the event, so the pending byte is handled first and the next
        // one is requested afterwards.
        size_t length = app_usbd_cdc_acm_rx_size(&m_cli_cdc_acm);
        if (length > 0)
        {
            cli_rx_process(&m_rx_char, 1);
            cli_tx_pump();
        }

        ret_code_t ret = app_usbd_cdc_acm_read(&m_cli_cdc_acm, &m_rx_char, sizeof(m_rx_char));
        if (ret == NRF_SUCCESS)
        {
            continue;
        }

        if (ret == NRF_ERROR_IO_PENDING)
        {
            return;
        }

        NRF_LOG_ERROR("CLI read failed: %d", ret);
        return;
    }
}

static void cli_ctrl_ev_handler(app_usbd_class_inst_t const * p_inst,
                                app_usbd_cdc_acm_user_event_t event)
{
    switch (event)
    {
        case APP_USBD_CDC_ACM_USER_EVT_PORT_OPEN:
        {
            m_port_opened = true;
            cli_rx_poll();
            break;
        }

        case APP_USBD_CDC_ACM_USER_EVT_PORT_CLOSE:
        {
            m_port_opened = false;
            break;
        }

        case APP_USBD_CDC_ACM_USER_EVT_RX_DONE:
        {
            cli_rx_poll();
            break;
        }

        case APP_USBD_CDC_ACM_USER_EVT_TX_DONE:
        {
            m_tx_busy = false;
            cli_tx_pump();
            break;
        }

        default:
            break;
    }
}

void cli_ctrl_init(void)
{
    app_usbd_class_inst_t const * p_class = app_usbd_cdc_acm_class_inst_get(&m_cli_cdc_acm);

    ret_code_t ret = app_usbd_class_append(p_class);
    APP_ERROR_CHECK(ret);

    cli_line_reset();
}
