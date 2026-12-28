#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>

int main(void) {
    cJSON *ok = strict_json("{\"version\":1,\"code\":[\"alice\",\"bob-1\"],\"firmware\":[],\"issues\":[]}");
    assert(ok);
    assert(valid_credits(ok));
    assert(credit_names(ok, "code"));
    assert(credit_names(ok, "firmware"));
    assert(credit_names(ok, "issues"));
    cJSON_AddStringToObject(ok, "last_reviewed_at", "2026-12-28T17:52:36Z");
    assert(valid_credits(ok));
    cJSON *date = cJSON_GetObjectItemCaseSensitive(ok, "last_reviewed_at");
    for (size_t i = 0; i < 4; i++) {
        const char *invalid[] = {"2026-02-29T00:00:00Z", "2026-12-28T24:00:00Z", "2026-12-28", "2026-12-28T17:52:36+01:00"};
        cJSON_SetValuestring(date, invalid[i]);
        assert(!valid_credits(ok));
    }
    cJSON_SetValuestring(date, "2024-02-29T00:00:00Z");
    assert(valid_credits(ok));
    cJSON_AddStringToObject(ok, "unexpected", "field");
    assert(!valid_credits(ok));
    cJSON_Delete(ok);
    cJSON *bad = strict_json("{\"code\":[\"<script>\"]}");
    assert(bad && !credit_names(bad, "code"));
    cJSON_Delete(bad);
    bad = strict_json("{\"code\":[\"Alice\",\"alice\"]}");
    assert(bad && !credit_names(bad, "code"));
    cJSON_Delete(bad);
    assert(!strict_json("{\"code\":[],\"code\":[]}"));
    puts("PASS: credits usernames, optional UTC review cutoff and unknown fields validated");
    return 0;
}
