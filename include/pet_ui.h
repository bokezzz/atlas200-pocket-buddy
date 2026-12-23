#ifndef PET_UI_H
#define PET_UI_H

#include <stdint.h>
#include <stdio.h>

#include "pet_config.h"
#include "pet_core.h"

typedef struct {
    uint8_t buf[OLED_PAGES][OLED_WIDTH];
    uint8_t dirty_pages; /* bit p set => page p changed */
} OledCanvas;

void pet_ui_init(OledCanvas *canvas);
void pet_ui_render(OledCanvas *canvas, const PetState *pet, uint8_t anim_frame);
void pet_ui_dump_ascii(const OledCanvas *canvas, FILE *out);

#endif /* PET_UI_H */
