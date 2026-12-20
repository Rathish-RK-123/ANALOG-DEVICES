#define MXC_UART2 0
#define MXC_UART_APB_CLK 0
int MXC_UART_Init(int,int,int); void MXC_UART_ClearRXFIFO(int); int MXC_UART_WriteCharacter(int,uint8_t);
unsigned MXC_UART_GetRXFIFOAvailable(int); int MXC_UART_ReadCharacterRaw(int);
unsigned MXC_UART_GetTXFIFOAvailable(int); int MXC_UART_WriteCharacterRaw(int,uint8_t);
