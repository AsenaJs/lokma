#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned int domain;
    int code;
    char *message;
} GError;

typedef struct {
    const char *name;
    int kind;
} Attribute;

typedef struct {
    const char *name;
    int flags;
    Attribute attributes[32];
    int reserved;
    void *reserved_pointers[7];
} Schema;

typedef struct Item {
    struct Item *next;
    char *service;
    char *account;
    char *password;
} Item;

static Item *items;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local int outstanding;

int standin_outstanding(void)
{
    return outstanding;
}

static void fail(GError **error, int code, const char *message)
{
    GError *made = calloc(1, sizeof(*made));
    made->code = code;
    made->message = strdup(message);
    *error = made;
    outstanding++;
}

void g_error_free(GError *error)
{
    free(error->message);
    free(error);
    outstanding--;
}

static int attributes(const Schema *schema, va_list list, const char **service, const char **account, GError **error)
{
    const char *first = va_arg(list, const char *);
    *service = va_arg(list, const char *);
    const char *second = va_arg(list, const char *);
    *account = va_arg(list, const char *);
    const char *end = va_arg(list, const char *);
    if (strcmp(schema->name, "com.oven-sh.bun.Secret") || strcmp(schema->attributes[0].name, "service")
        || strcmp(schema->attributes[1].name, "account") || schema->attributes[2].name || strcmp(first, "service")
        || strcmp(second, "account") || end) {
        fail(error, 1, "not the schema of Bun.secrets");
        return 0;
    }
    if (!strcmp(*service, "broken")) {
        fail(error, 7, "the service is broken");
        return 0;
    }
    return 1;
}

static Item **find(const char *service, const char *account)
{
    Item **item = &items;
    while (*item && (strcmp((*item)->service, service) || strcmp((*item)->account, account)))
        item = &(*item)->next;
    return item;
}

int secret_password_store_sync(const Schema *schema, const char *collection, const char *label, const char *password,
    void *cancellable, GError **error, ...)
{
    const char *service, *account;
    va_list list;
    va_start(list, error);
    int usable = attributes(schema, list, &service, &account, error);
    va_end(list);
    char expected[512];
    if (!usable || collection || cancellable || !strcmp(service, "refused"))
        return 0;
    snprintf(expected, sizeof(expected), "%s/%s", service, account);
    if (strcmp(label, expected)) {
        fail(error, 2, "not the label of Bun.secrets");
        return 0;
    }
    pthread_mutex_lock(&lock);
    Item **item = find(service, account);
    if (!*item) {
        *item = calloc(1, sizeof(**item));
        (*item)->service = strdup(service);
        (*item)->account = strdup(account);
    }
    free((*item)->password);
    (*item)->password = strdup(password);
    pthread_mutex_unlock(&lock);
    return 1;
}

char *secret_password_lookup_sync(const Schema *schema, void *cancellable, GError **error, ...)
{
    const char *service, *account;
    va_list list;
    va_start(list, error);
    int usable = attributes(schema, list, &service, &account, error);
    va_end(list);
    if (!usable || cancellable)
        return NULL;
    pthread_mutex_lock(&lock);
    Item *item = *find(service, account);
    char *password = item ? strdup(item->password) : NULL;
    pthread_mutex_unlock(&lock);
    if (password)
        outstanding++;
    return password;
}

int secret_password_clear_sync(const Schema *schema, void *cancellable, GError **error, ...)
{
    const char *service, *account;
    va_list list;
    va_start(list, error);
    int usable = attributes(schema, list, &service, &account, error);
    va_end(list);
    if (!usable || cancellable)
        return 0;
    pthread_mutex_lock(&lock);
    Item **place = find(service, account);
    Item *item = *place;
    if (item)
        *place = item->next;
    pthread_mutex_unlock(&lock);
    if (!item)
        return 0;
    free(item->service);
    free(item->account);
    free(item->password);
    free(item);
    return 1;
}

void secret_password_free(char *password)
{
    free(password);
    outstanding--;
}
