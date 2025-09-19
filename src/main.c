#include <stdbool.h>
#include <stdio.h>
#include <io.h>
#include <windows.h>

// #define DEBUG
#include "z80/debug.c"

#include "win32/MiniFB.h"
#include "win32/audio.h"
#include "z80/z80.h"
#include "bios.h"
#include "6847font.h"

static const uint32_t mc6847_colors[16] = {
    0x000000, // 0: Black
    0x008000, // 1: Green
    0x808000, // 2: Yellow
    0x000080, // 3: Blue
    0x800000, // 4: Red
    0xC0C080, // 5: Buff (Cream)
    0x008080, // 6: Cyan
    0x800080, // 7: Magenta
    0xFF8000, // 8: Orange
    0x00FF00, // 9: Bright Green
    0xFFFF00, // 10: Bright Yellow
    0x0000FF, // 11: Bright Blue
    0xFF0000, // 12: Bright Red
    0xFFFFC0, // 13: Bright Buff
    0x00FFFF, // 14: Bright Cyan
    0xFF00FF  // 15: Bright Magenta
};
#define SCREEN_WIDTH 256
#define SCREEN_HEIGHT 192
#define CHAR_WIDTH 8
#define CHAR_HEIGHT 12
#define VIDEO_RAM_SIZE 0x1000

static uint8_t vz_keyboard_latch = 0; // Holds last write address A2:A0
static uint8_t *key_status;
static char last_key_down;
Z80 cpu;

uint8_t SCREEN[SCREEN_WIDTH * SCREEN_HEIGHT] = {0};

uint8_t RAM[16384];
uint8_t VRAM[VIDEO_RAM_SIZE];

volatile uint8_t ctrl_latch;

void WrZ80(register word address, const register byte value) {
    // printf("WrZ80 %x %x\n", address, value);
    // Video RAM
    if (address >= 0x7000 && address < 0x7800) {
        // printf("VRAM write 0x%x %x %c\n", address, value, value);
        VRAM[address - 0x7000] = value;
        return;
    }
    // Main RAM
    if (address >= 0x7800 && address <= 0xBFFF) {
        // printf("RAM write 0x%x %x\n",address, value);
        RAM[address - 0x7800] = value;
        return;
    }
    // Control latch (cassette/speaker/VDP control) at 0x6800–0x6FFF
    if (address >= 0x6800 && address < 0x7000) {
        vz_keyboard_latch = address & 0x07; // A0-A2 select row
        ctrl_latch = value;
        // Bit decoding (speaker, VDG mode, etc.) would go here:contentReference[oaicite:30]{index=30}.
        // e.g., bool speakerA = value & 0x01; bool speakerB = value & 0x20; etc.
        // printf("CTRL write 0x%x %x\n", address, value);
        return;
    }
    // Writes to other areas (e.g. 0x4000–0x67FF) are ignored.
}
static const unsigned char key_matrix[8][6] = {
    { 'T', 'W', 0, 'E', 'Q', 'R' },
    { 'G', 'S', VK_CONTROL, 'D', 'A', 'F' }, // CTRL
    { 'B', 'X', VK_SHIFT, 'C', 'Z', 'V' }, // SHIFT
    { '5', '2', 0, '3', '1', '4' },
    { 'N', VK_OEM_PERIOD, 0, VK_OEM_COMMA, VK_SPACE, 'M' }, // SPC
    { '6', '9', VK_OEM_MINUS, '8', '0', '7' },
    { 'Y', 'O', VK_RETURN, 'I', 'P', 'U' }, // RETN
    { 'H', 'L', VK_OEM_1, 'K', '@', 'J' },
};

byte RdZ80(const register word address) {
    // BIOS
    if (address < 0x4000) {
        return BIOS[address];
    }

    // Keyboard read (memory-mapped at 0x6800–0x6FFF)
    if (address >= 0x6800 && address < 0x7000) {


        uint8_t value = 0x3f;  // bits 0–5 high (no key pressed)

        const uint8_t inverted = 0xff - (address & 0xff);
        uint8_t row = 0;
        switch (inverted) {
            case 1: row = 0; break;
            case 2: row = 1; break;
            case 4: row = 2; break;
            case 8: row = 3; break;
            case 16: row = 4; break;
            case 32: row = 5; break;
            case 64: row = 6; break;
            case 128: row = 7; break;
            default: return last_key_down != 0 ? 1 : value;
        }


        for (int col = 0; col < 6; ++col) {
            if (key_status[key_matrix[row][col]] ) {
                 value &= ~(1 << col);
                // printf("address %x value %x %c %d\n", address, value, key_matrix[row][col], key_matrix[row][col]);
            }
        }




        return value | 0xc0; // bits 6–7 unused/pulled high
    }

    // Video RAM
    if (address >= 0x7000 && address < 0x7800) {
        return VRAM[address - 0x7000];
    }

    // Main RAM
    if (address >= 0x7800 && address <= 0xBFFF) {
        // printf("ram read %x\n", address);
        return RAM[address - 0x7800];
    }


    // Unmapped memory (e.g., 0x4000–0x67FF or above 0xBFFF): return 0xFF (bus float)
    return 0xFF;
}

byte InZ80(register word port) {
    // Joystick interface (ports 0x20–0x2F)
    if ((port & 0xF0) == 0x20) {
        // Stub: no joystick movement -> all bits high
        return 0xFF;
    }
    // Bank switch registers (0x70–0x7F)
    if ((port & 0xF0) == 0x70) {
        // Return current bank (stub: 0)
        return 0x00;
    }
    // Other ports (printer, modem, etc.) not implemented
    return 0xFF;
}

void OutZ80(register word port, register byte value) {
    // Printer ports 0x00–0x0F (ignored in this stub)
    if ((port & 0xF0) == 0x00) {
        // e.g., send data to printer
        return;
    }
    // Floppy controller 0x10–0x1F (ignored)
    if ((port & 0xF0) == 0x10) {
        return;
    }
    // Joystick outputs 0x20–0x2F (usually unused for read-only joysticks)
    if ((port & 0xF0) == 0x20) {
        return;
    }
    // Modem 0x30–0x3F (ignored)
    if ((port & 0xF0) == 0x30) {
        return;
    }
    // Bank switch 0x70–0x7F (select memory bank)
    if ((port & 0xF0) == 0x70) {
        // value selects bank (stub: do nothing)
        return;
    }
    // Other ports: no action
}

void PatchZ80(register Z80 *R) {
}


void HandleInput(WPARAM wParam, BOOL isKeyDown) {
    last_key_down = isKeyDown ? wParam : 0;
}

static inline size_t readfile(const char *pathname, uint8_t *dst) {
    FILE *file = fopen(pathname, "rb");
    fseek(file, 0, SEEK_END);
    const size_t rom_size = ftell(file);

    fseek(file, 0, SEEK_SET);

    fread(dst, sizeof(uint8_t), rom_size, file);
    fclose(file);
    return rom_size;
}

void render_text_mode() {
    const int cols = SCREEN_WIDTH / CHAR_WIDTH;
    const int rows = SCREEN_HEIGHT / CHAR_HEIGHT;

    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            uint8_t char_code = VRAM[y * cols + x] & 0x7F;
            for (int cy = 0; cy < CHAR_HEIGHT; ++cy) {
                uint8_t line = mc6847_font[(char_code & 0x3f) * 12 + cy];
                for (int cx = 0; cx < CHAR_WIDTH; ++cx) {
                    bool pixel_on = line & (0x80 >> cx);
                    int px = x * CHAR_WIDTH + cx;
                    int py = y * CHAR_HEIGHT + cy;
                    SCREEN[py * SCREEN_WIDTH + px] = pixel_on ? 9 : 1;
                }
            }
        }
    }
}
// Render graphics modes
void render_graphics() {
    int width, height, colors, bytes_per_line;

    width = 128; height = 64; colors = 4; bytes_per_line = 32;
    /*
    switch (vdg->current_mode) {
        case MODE_CG1: width = 64; height = 64; colors = 4; bytes_per_line = 32; break;
        case MODE_RG1: width = 128; height = 64; colors = 2; bytes_per_line = 16; break;
        case MODE_CG2: width = 128; height = 64; colors = 4; bytes_per_line = 32; break;
        case MODE_RG2: width = 128; height = 96; colors = 2; bytes_per_line = 16; break;
        case MODE_CG3: width = 128; height = 96; colors = 4; bytes_per_line = 32; break;
        case MODE_RG6: width = 128; height = 192; colors = 2; bytes_per_line = 16; break;
        case MODE_CG6: width = 128; height = 192; colors = 4; bytes_per_line = 32; break;
        default: return;
    }*/

    int scale_x = SCREEN_WIDTH / width;
    int scale_y = SCREEN_HEIGHT / height;

    for (int y = 0; y < height; y++) {
        for (int x = 0; x < bytes_per_line; x++) {

            uint8_t data = VRAM[y * bytes_per_line + x];

            if (colors == 2) {
                // 2-color modes (1 bit per pixel)
                for (int bit = 0; bit < 8; bit++) {
                    uint8_t pixel = (data & (0x80 >> bit)) ? 1 : 0;
                    uint8_t color_index = pixel ? 2 : 1;
                    // uint8_t color_index = pixel ? (vdg->css ? 6 : 2) : (vdg->css ? 4 : 1);

                    int pixel_x = x * 8 + bit;
                    for (int sy = 0; sy < scale_y; sy++) {
                        for (int sx = 0; sx < scale_x; sx++) {
                            int screen_x = pixel_x * scale_x + sx;
                            int screen_y = y * scale_y + sy;

                            if (screen_x < SCREEN_WIDTH && screen_y < SCREEN_HEIGHT) {
                               SCREEN[screen_y * SCREEN_WIDTH + screen_x] = color_index;
                            }
                        }
                    }
                }
            } else {
                // 4-color modes (2 bits per pixel)
                for (int px = 0; px < 4; px++) {
                    uint8_t pixel = (data >> (6 - px * 2)) & 3;
                    uint8_t color_index = pixel + 0;

                    int pixel_x = x * 4 + px;
                    for (int sy = 0; sy < scale_y; sy++) {
                        for (int sx = 0; sx < scale_x; sx++) {
                            int screen_x = pixel_x * scale_x + sx;
                            int screen_y = y * scale_y + sy;

                            if (screen_x < SCREEN_WIDTH && screen_y < SCREEN_HEIGHT) {
                               SCREEN[screen_y * SCREEN_WIDTH + screen_x] = color_index;
                            }
                        }
                    }
                }
            }
        }
    }
}
// Lookup table for artifact colors (example colors)
static const uint32_t artifact_colors[4] = {
    0x000000, // 00 = black
    0x00FF00, // 01 = green
    0xFF00FF, // 10 = purple
    0xFF8000  // 11 = orange
};
void render_graphics_mode() {
    // Mode: 256x192, 1bpp or color graphics depending on GM2
    for (int y = 0; y < SCREEN_HEIGHT; ++y) {
        for (int x_byte = 0; x_byte < SCREEN_WIDTH / 8; ++x_byte) {
            uint16_t addr = y * (SCREEN_WIDTH / 8) + x_byte;
            if (addr >= VIDEO_RAM_SIZE) return;
            uint8_t byte = VRAM[addr];
            int color_index = (byte >> 5) & 0x07; // use upper bits for color
            for (int bit = 0; bit < 8; ++bit) {
                bool pixel = byte & (0x80 >> bit);

                SCREEN[y * SCREEN_WIDTH + x_byte * 8 + bit] = pixel ? color_index : 0;
            }
        }
    }
}
void render_graphics_mode1() {
    // Each byte encodes 8 pixels, processed in pairs for artifact colors
    for (int y = 0; y < SCREEN_HEIGHT; ++y) {
        for (int x_byte = 0; x_byte < SCREEN_WIDTH / 8; ++x_byte) {
            uint16_t addr = y * (SCREEN_WIDTH / 8) + x_byte;
            if (addr >= VIDEO_RAM_SIZE) return;
            uint8_t byte = VRAM[addr];

            for (int pair = 0; pair < 4; ++pair) {
                // Extract two bits (pixel pair)
                int bit1 = (byte >> (7 - pair * 2)) & 1;
                int bit2 = (byte >> (6 - pair * 2)) & 1;
                int pattern = (bit1 << 1) | bit2;

                uint32_t color = artifact_colors[pattern];

                // Each pair covers 2 pixels horizontally
                int px_base = x_byte * 8 + pair * 2;
                int py = y;

                SCREEN[py * SCREEN_WIDTH + px_base] = color;
                SCREEN[py * SCREEN_WIDTH + px_base + 1] = color;
            }
        }
    }
}

void laser310_frame() {
    IntZ80(&cpu, INT_IRQ);
    ExecZ80(&cpu, 262*227);// Cpu cycles per frame
if (ctrl_latch >> 3 & 1) {
    render_graphics();
} else {
    render_text_mode();
}

    // printf("pc %d\n", &cpu.PC.W);
}


static int load_vzfile(const char *path)
{
    int fd = open(path, 0x0000);
    static uint8_t hdr[24];
    uint16_t addr;
    if (fd == -1) {
        perror(path);
        return -1;
    }
   long filesize = _filelength(fd);

    if (read(fd, hdr, 24) != 24 || memcmp(hdr, "VZF0", 4) || (hdr[21] & 0xFE) != 0xF0) {
        fprintf(stderr,"%s: not a valid VZ file.\n", path);
        return -1;
    }
    addr = hdr[22] | (hdr[23] << 8);
    
    printf("Loading \"%.17s\" to 0x%X (type %02X).\n",
        hdr + 4, addr, hdr[21]);
    printf("%x %x\n", (addr - 0x7800), 65536 - (addr - 0x7800));
    addr += read(fd, RAM + (addr - 0x7800), filesize - 24);

    printf("%x\n", addr);

    close(fd);
    if (hdr[21] == 0xF0) {
        RAM[0xA4] = hdr[22];	/* Start of BASIC program */
        RAM[0xA5] = hdr[23];
        RAM[0xF9] = addr;	/* End of BASIC program */
        RAM[0xFA] = addr >> 8;
        RAM[0xFB] = addr;	/* Start of DIMensioned variables */
        RAM[0xFC] = addr >> 8;
        RAM[0xFD] = addr;	/* Interrupt hook pointer */
        RAM[0xFE] = addr >> 8;
    } else {
        RAM[0x8E] = hdr[22];	/* Set USR vector */
        RAM[0x8F] = hdr[23];
    }
    return 0;
}
int main(const int argc, char **argv) {
    const int scale = argc > 2 ? atoi(argv[1]) : 4;

    if (!argv[1]) {
        printf("Usage: laser310.exe <rom.bin> [scale_factor]\n");
        // return EXIT_FAILURE;
    }



    if (!mfb_open("Laser 310", SCREEN_WIDTH, SCREEN_HEIGHT, scale))
        return EXIT_FAILURE;

    key_status = (uint8_t *) mfb_keystatus();


    CreateThread(NULL, 0, SoundThread, NULL, 0, NULL);
    CreateThread(NULL, 0, TicksThread, NULL, 0, NULL);


    // memset(RAM, 0, sizeof(RAM));
    // memset(VRAM, 0, sizeof(VRAM));
    ResetZ80(&cpu);
    // cpu.AF.W = 0x44;
    // cpu.BC.W = 0x1D1E;
    // cpu.DE.W = 0x


    mfb_set_pallete_array(mc6847_colors, 0, 16);


    uint32_t frames = 0;
    do {
       laser310_frame();
        if (frames++ == 60*1) {
            const char *filename = argv[1];
            // const size_t len = strlen(filename);
            load_vzfile(filename);
        }
    } while (mfb_update(SCREEN, 60) != -1);

    return EXIT_FAILURE;
}
