/* On-device test: round trip, wrong password, tamper detection, KDF timing. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/gfx.h"
#include "../src/vault.h"

#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); return 1; } printf("ok   %s\n", msg); } while (0)

int main(void) {
  const char *p = "/data/local/tmp/vtest.alm";
  unlink(p);
  unlink("/data/local/tmp/vtest.alm.fail");
  unlink("/data/local/tmp/vtest.alm.bak");
  vault_init(p);
  uint64_t t0 = now_ms();
  int rc = vault_create("correct horse"); printf("rc=%d\n", rc);
  CHECK(rc == 0, "create");
  printf("     create (kdf+save) %llu ms\n", (unsigned long long)(now_ms() - t0));
  ventry_t *e = vault_add();
  e->kind = V_LOGIN;
  strcpy(e->title, "GitHub");
  strcpy(e->user, "me@example.com");
  vault_genpass(e->pass, 24, 1);
  strcpy(e->notes, "multi\nline note with \"quotes\" and \xd8\xb9\xd8\xb1\xd8\xa8\xd9\x8a");
  char pass_copy[V_PASS];
  strcpy(pass_copy, e->pass);
  CHECK(vault_save() == 0, "save with entry");
  vault_lock();
  CHECK(V.n == 0 && !V.unlocked, "lock wipes memory");
  CHECK(vault_unlock("wrong") == -1, "wrong password rejected");
  t0 = now_ms();
  CHECK(vault_unlock("correct horse") == 0, "unlock");
  printf("     unlock %llu ms\n", (unsigned long long)(now_ms() - t0));
  CHECK(V.n == 1 && !strcmp(V.e[0].pass, pass_copy) && !strcmp(V.e[0].title, "GitHub"), "content round trip");
  CHECK(strstr(V.e[0].notes, "\xd8\xb9") != 0 && strchr(V.e[0].notes, '\n'), "utf-8 + newlines kept");
  vault_lock();
  FILE *f = fopen(p, "r+b"); /* flip one ciphertext bit */
  fseek(f, -3, SEEK_END);
  int c = fgetc(f);
  fseek(f, -3, SEEK_END);
  fputc(c ^ 1, f);
  fclose(f);
  CHECK(vault_unlock("correct horse") == -1, "tamper detected");
  CHECK(vault_unlock("nope") == -1, "third failure counted");
  CHECK(vault_fail_delay() > 0, "throttle delay after 3 failures");
  CHECK(vault_unlock("correct horse") == -3, "attempts refused while throttled");
  printf("ALL PASS\n");
  unlink(p);
  unlink("/data/local/tmp/vtest.alm.fail");
  unlink("/data/local/tmp/vtest.alm.bak");
  return 0;
}
