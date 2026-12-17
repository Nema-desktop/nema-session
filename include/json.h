#ifndef NEMA_JSON_H
#define NEMA_JSON_H
#include "nema.h"

/* A minimal JSON reader (no dependency) for compositor IPC output. */
typedef enum { NJ_NULL, NJ_BOOL, NJ_NUM, NJ_STR, NJ_ARR, NJ_OBJ } NemaJsonType;

typedef struct NemaJson {
    NemaJsonType type;
    gboolean     b;
    double       num;
    char        *str;
    GPtrArray   *items;   /* array elements, or object values */
    GPtrArray   *keys;    /* object keys (same order as items) */
} NemaJson;

NemaJson *nema_json_parse(const char *text, GError **err);
void      nema_json_free(gpointer j);
const NemaJson *nema_json_get(const NemaJson *obj, const char *key);
const char *nema_json_str(const NemaJson *j);                  /* NULL unless a string */
double      nema_json_num(const NemaJson *j, double fallback); /* fallback unless a number */
#endif
