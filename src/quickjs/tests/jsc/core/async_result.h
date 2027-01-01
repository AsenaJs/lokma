static void Test262_asyncResult(FILE *to, const char *said)
{
    if (!strcmp(said, "Test262:AsyncTestComplete"))
        fputs("ok", to);
    else
        fprintf(to, "async failure: %s", *said ? said : "$DONE was not called");
}
