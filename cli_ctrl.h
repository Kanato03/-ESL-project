#ifndef CLI_CTRL_H
#define CLI_CTRL_H

#include <stdbool.h>
#include <stdint.h>

#define CLI_CTRL_TX_BUFFER_SIZE    256
#define CLI_CTRL_LINE_BUFFER_SIZE  64

void cli_ctrl_init(void);

#endif
