#include <string.h>

#include "app_utils.h"
#include "nrfx_nvmc.h"

#include "color_storage.h"

#define COLOR_STORAGE_PAGE_ADDR  0xDE000
#define COLOR_STORAGE_PAGE_SIZE  0x1000
#define COLOR_STORAGE_MAGIC      0xC0105EEFUL
#define COLOR_STORAGE_RECORD_WORDS  8
#define ERASED_WORD              0xFFFFFFFFUL

typedef struct
{
    uint32_t words[COLOR_STORAGE_RECORD_WORDS];
} record_t;

typedef struct
{
    bool used;
    char name[COLOR_STORAGE_NAME_SIZE];
    hsv_t hsv;
} slot_t;

static const record_t * const m_records = (const record_t *)COLOR_STORAGE_PAGE_ADDR;

static uint32_t hsv_pack(hsv_t hsv)
{
    return ((uint32_t)hsv.h << 16) | ((uint32_t)hsv.s << 8) | hsv.v;
}

static hsv_t hsv_unpack(uint32_t data)
{
    hsv_t hsv;

    hsv.h = (uint16_t)(data >> 16);
    hsv.s = (uint8_t)(data >> 8);
    hsv.v = (uint8_t)data;
    return hsv;
}

static bool hsv_is_valid(hsv_t hsv)
{
    return hsv.h <= HUE_MAX && hsv.s <= SATURATION_MAX && hsv.v <= BRIGHTNESS_MAX;
}

static bool name_is_valid(const char * p_name)
{
    if (p_name == NULL || p_name[0] == '\0')
    {
        return false;
    }

    for (size_t i = 0; i < (COLOR_STORAGE_NAME_SIZE - 1); i++)
    {
        if (p_name[i] == '\0')
        {
            return true;
        }
    }

    return p_name[COLOR_STORAGE_NAME_SIZE - 1] == '\0';
}

static bool record_is_free(const record_t * p_record)
{
    for (size_t i = 0; i < COLOR_STORAGE_RECORD_WORDS; i++)
    {
        if (p_record->words[i] != ERASED_WORD)
        {
            return false;
        }
    }

    return true;
}

static uint32_t record_count(void)
{
    return COLOR_STORAGE_PAGE_SIZE / sizeof(record_t);
}

static uint32_t free_record_find(void)
{
    uint32_t count = record_count();

    for (uint32_t i = 0; i < count; i++)
    {
        if (record_is_free(&m_records[i]))
        {
            return i;
        }
    }

    return count;
}

static bool record_name_is_valid(const record_t * p_record)
{
    const char * p_name = (const char *)&p_record->words[0];

    for (size_t i = 0; i < (COLOR_STORAGE_NAME_SIZE - 1); i++)
    {
        if (p_name[i] == '\0')
        {
            return true;
        }
    }

    return p_name[COLOR_STORAGE_NAME_SIZE - 1] == '\0';
}

static bool record_is_valid(const record_t * p_record)
{
    return p_record->words[5] == COLOR_STORAGE_MAGIC &&
           p_record->words[6] < COLOR_STORAGE_MAX_COLORS &&
           record_name_is_valid(p_record);
}

static void slots_load(slot_t slots[COLOR_STORAGE_MAX_COLORS])
{
    memset(slots, 0, sizeof(slot_t) * COLOR_STORAGE_MAX_COLORS);

    uint32_t count = record_count();

    for (uint32_t i = 0; i < count; i++)
    {
        const record_t * p_record = &m_records[i];
        if (!record_is_valid(p_record))
        {
            continue;
        }

        uint8_t slot_index = (uint8_t)p_record->words[6];
        slot_t * p_slot = &slots[slot_index];

        if (p_record->words[4] == ERASED_WORD)
        {
            p_slot->used = false;
            p_slot->name[0] = '\0';
            continue;
        }

        hsv_t hsv = hsv_unpack(p_record->words[4]);
        if (!hsv_is_valid(hsv))
        {
            continue;
        }

        p_slot->used = true;
        memcpy(p_slot->name, &p_record->words[0], COLOR_STORAGE_NAME_SIZE);
        p_slot->hsv = hsv;
    }
}

static uint8_t slot_find(const slot_t slots[COLOR_STORAGE_MAX_COLORS], const char * p_name)
{
    for (uint8_t i = 0; i < COLOR_STORAGE_MAX_COLORS; i++)
    {
        if (slots[i].used && strcmp(slots[i].name, p_name) == 0)
        {
            return i;
        }
    }

    return COLOR_STORAGE_MAX_COLORS;
}

static uint8_t slot_find_free(const slot_t slots[COLOR_STORAGE_MAX_COLORS])
{
    for (uint8_t i = 0; i < COLOR_STORAGE_MAX_COLORS; i++)
    {
        if (!slots[i].used)
        {
            return i;
        }
    }

    return COLOR_STORAGE_MAX_COLORS;
}

static void record_write_raw(uint32_t index,
                             const char * p_name,
                             hsv_t hsv,
                             uint8_t slot_index,
                             bool deleted)
{
    uint32_t addr = (uint32_t)&m_records[index];
    uint32_t name_words[4] = { 0 };
    if (p_name != NULL)
    {
        memcpy(name_words, p_name, strlen(p_name) + 1);
    }

    for (size_t i = 0; i < 4; i++)
    {
        nrfx_nvmc_word_write(addr + (i * sizeof(uint32_t)), name_words[i]);
        while (!nrfx_nvmc_write_done_check()) {}
    }

    nrfx_nvmc_word_write(addr + (4 * sizeof(uint32_t)), deleted ? ERASED_WORD : hsv_pack(hsv));
    while (!nrfx_nvmc_write_done_check()) {}

    nrfx_nvmc_word_write(addr + (5 * sizeof(uint32_t)), COLOR_STORAGE_MAGIC);
    while (!nrfx_nvmc_write_done_check()) {}

    nrfx_nvmc_word_write(addr + (6 * sizeof(uint32_t)), slot_index);
    while (!nrfx_nvmc_write_done_check()) {}

    nrfx_nvmc_word_write(addr + (7 * sizeof(uint32_t)), ERASED_WORD);
    while (!nrfx_nvmc_write_done_check()) {}

}

static void record_write(const char * p_name,
                         hsv_t hsv,
                         uint8_t slot_index,
                         bool deleted)
{
    uint32_t index = free_record_find();

    if (index < record_count())
    {
        record_write_raw(index, p_name, hsv, slot_index, deleted);
        return;
    }

    slot_t slots[COLOR_STORAGE_MAX_COLORS];
    slots_load(slots);

    if (deleted)
    {
        slots[slot_index].used = false;
    }
    else
    {
        slots[slot_index].used = true;
        strncpy(slots[slot_index].name, p_name, COLOR_STORAGE_NAME_SIZE - 1);
        slots[slot_index].name[COLOR_STORAGE_NAME_SIZE - 1] = '\0';
        slots[slot_index].hsv = hsv;
    }

    app_error_check(nrfx_nvmc_page_erase(COLOR_STORAGE_PAGE_ADDR));

    index = 0;
    for (uint8_t i = 0; i < COLOR_STORAGE_MAX_COLORS; i++)
    {
        if (slots[i].used)
        {
            record_write_raw(index++, slots[i].name, slots[i].hsv, i, false);
        }
    }
}

bool color_storage_add(const char * p_name, hsv_t hsv)
{
    if (!name_is_valid(p_name) || !hsv_is_valid(hsv))
    {
        return false;
    }

    slot_t slots[COLOR_STORAGE_MAX_COLORS];
    slots_load(slots);

    uint8_t slot_index = slot_find(slots, p_name);
    if (slot_index == COLOR_STORAGE_MAX_COLORS)
    {
        slot_index = slot_find_free(slots);
        if (slot_index == COLOR_STORAGE_MAX_COLORS)
        {
            return false;
        }
    }

    record_write(p_name, hsv, slot_index, false);
    return true;
}

bool color_storage_remove(const char * p_name)
{
    if (!name_is_valid(p_name))
    {
        return false;
    }

    slot_t slots[COLOR_STORAGE_MAX_COLORS];
    slots_load(slots);

    uint8_t slot_index = slot_find(slots, p_name);
    if (slot_index == COLOR_STORAGE_MAX_COLORS)
    {
        return false;
    }

    record_write(p_name, (hsv_t){ 0 }, slot_index, true);
    return true;
}

bool color_storage_find(const char * p_name, hsv_t * p_hsv)
{
    if (!name_is_valid(p_name) || p_hsv == NULL)
    {
        return false;
    }

    slot_t slots[COLOR_STORAGE_MAX_COLORS];
    slots_load(slots);

    uint8_t slot_index = slot_find(slots, p_name);
    if (slot_index == COLOR_STORAGE_MAX_COLORS)
    {
        return false;
    }

    *p_hsv = slots[slot_index].hsv;
    return true;
}

uint8_t color_storage_count(void)
{
    slot_t slots[COLOR_STORAGE_MAX_COLORS];
    slots_load(slots);

    uint8_t count = 0;
    for (uint8_t i = 0; i < COLOR_STORAGE_MAX_COLORS; i++)
    {
        if (slots[i].used)
        {
            count++;
        }
    }

    return count;
}

bool color_storage_get(uint8_t index,
                       char * p_name,
                       size_t name_size,
                       hsv_t * p_hsv)
{
    if (p_name == NULL || name_size < COLOR_STORAGE_NAME_SIZE || p_hsv == NULL)
    {
        return false;
    }

    slot_t slots[COLOR_STORAGE_MAX_COLORS];
    slots_load(slots);

    uint8_t found = 0;
    for (uint8_t i = 0; i < COLOR_STORAGE_MAX_COLORS; i++)
    {
        if (!slots[i].used)
        {
            continue;
        }

        if (found == index)
        {
            memcpy(p_name, slots[i].name, COLOR_STORAGE_NAME_SIZE);
            *p_hsv = slots[i].hsv;
            return true;
        }

        found++;
    }

    return false;
}

void color_storage_erase(void)
{
    app_error_check(nrfx_nvmc_page_erase(COLOR_STORAGE_PAGE_ADDR));
}
