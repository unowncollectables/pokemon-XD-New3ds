/* One function of the game that answers with one field of a table row. */
#ifndef GETTERS_H
#define GETTERS_H
typedef struct Getter {
    const char* name;
    void (*call)(void);
    const char* table;
    int pointer;      /* takes the row's address; otherwise its number */
    int at, index;    /* byte in the row; what to pass where it asks which one */
    int size;         /* bytes there; 0: it answers with the row's address */
    int is_signed, is_float, bits, shift;
    int back_size, back_float, back_signed; /* what it returns */
    int truth;        /* only whether the field is zero */
    float times;
} Getter;
#ifdef __cplusplus
extern "C" {
#endif
extern const Getter getters[];
#ifdef __cplusplus
}
#endif
#endif
