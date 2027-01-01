typedef struct Child { pid_t pid; int number; FILE *answer, *errors; } Child;
static uint32_t birthsBefore, collectionsBefore;
static uint64_t birthsOfAll, collectionsOfAll;
static void judge(Child *c, int status)
{
    char line[4096];
    char first[400] = "", *door = NULL;
    uint32_t born, collected;
    rewind(c->errors);
    while (fgets(line, sizeof line, c->errors)) {
        line[strcspn(line, "\n")] = 0;
        if (sscanf(line, "%u births, %u collections", &born, &collected) == 2)
            birthsOfAll += born - birthsBefore, collectionsOfAll += collected - collectionsBefore;
        if ((door = strstr(line, "no body yet: "))) {
            snprintf(first, sizeof first, "%s", door + strlen("no body yet: "));
            break;
        }
        if (!*first && (strstr(line, "ERROR") || strstr(line, "ssert") || strstr(line, "ASSERT") || strstr(line, "error:") || strstr(line, "heap:")))
            snprintf(first, sizeof first, "%s", line);
    }
    first[strcspn(first, "\r\n")] = 0;
    if (WIFEXITED(status) && !WEXITSTATUS(status)) {
        CHECK(!fseek(c->answer, 0, SEEK_SET));
        static const char *const statuses[] = { "ran", "threw", "not run" };
        int statusByte = fgetc(c->answer);
        CHECK(statusByte >= 0 && (size_t)statusByte < sizeof statuses / sizeof *statuses);
        printf("%d\t%s\t", c->number, statuses[statusByte]);
        for (int ch; (ch = fgetc(c->answer)) != EOF;) {
            if (ch == '\\')
                fputs("\\\\", stdout);
            else if (ch == '\n' || ch == '\r' || ch == '\t' || ch == 0)
                fputs(ch == '\n' ? "\\n" : ch == '\r' ? "\\r" : ch == '\t' ? "\\t" : "\\0", stdout);
            else
                putchar(ch);
        }
        CHECK(!ferror(c->answer));
        putchar('\n');
    } else if (WIFEXITED(status) && WEXITSTATUS(status) == 70)
        printf("%d\tdoor\t%s\n", c->number, first);
    else if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM)
        printf("%d\tslow\tno end\n", c->number);
    else
        printf("%d\tcrash\t%s %d %s\n", c->number, WIFSIGNALED(status) ? "signal" : "exit", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status), first);
    fclose(c->answer);
    fclose(c->errors);
    c->pid = 0;
}
static char *readFile(const char *path, size_t *length)
{
    FILE *f = fopen(path, "r");
    CHECK(f);
    char *text = NULL;
    size_t size = 0;
    FILE *sink = open_memstream(&text, &size);
    CHECK(sink);
    char block[8192];
    for (size_t n; (n = fread(block, 1, sizeof block, f));)
        CHECK(fwrite(block, 1, n, sink) == n);
    CHECK(!ferror(f) && !fclose(f) && !fclose(sink));
    *length = size;
    return text;
}
