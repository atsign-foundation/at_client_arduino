/**
 * test_atclient_atkeys_file.c
 *
 * What reading an atKeys file makes of a field that is missing, null, or not
 * a string. The Dart SDK writes "apkamSymmetricKey" and "enrollmentId" as
 * null for keys with no enrollment, and reading such a file used to crash
 * (upstream at_c#747, ported here for #40).
 *
 * Ported from at_c/packages/atclient/tests/test_atkeys_file_from_string.c
 */

#include <unity.h>
#include <stdio.h>
#include <string.h>

#include "atclient/atkeys_file.h"
#include "atlogger/atlogger.h"

void setUp() {
  /* Each refused file is logged as an error, which these tests cause on purpose */
  atlogger_set_logging_level(ATLOGGER_LOGGING_LEVEL_NONE);
}
void tearDown() {}

static const char *GOOD[5] = {"\"cGtwdWI=\"", "\"cGtwcml2\"", "\"ZW5jcHVi\"", "\"ZW5jcHJpdg==\"", "\"c2VsZg==\""};

/* The five required fields, each a string, then |rest|. A NULL field is left out */
static void build(char *out, size_t out_size, const char *required[5], const char *rest) {
  static const char *names[5] = {"aesPkamPublicKey", "aesPkamPrivateKey", "aesEncryptPublicKey",
                                 "aesEncryptPrivateKey", "selfEncryptionKey"};
  size_t n = (size_t)snprintf(out, out_size, "{");
  for (int i = 0; i < 5; i++) {
    if (required[i] == NULL) {
      continue;
    }
    n += (size_t)snprintf(out + n, out_size - n, "\"%s\":%s,", names[i], required[i]);
  }
  snprintf(out + n, out_size - n, "\"@alice\":\"c2VsZg==\"%s}", rest);
}

static int read_file(const char *json, atclient_atkeys_file *file) {
  atclient_atkeys_file_init(file);
  return atclient_atkeys_file_from_string(file, json);
}

void test_a_file_with_neither_apkam_field_is_read(void) {
  char json[1024];
  atclient_atkeys_file file;
  build(json, sizeof(json), GOOD, "");
  TEST_ASSERT_EQUAL_INT(0, read_file(json, &file));
  TEST_ASSERT_FALSE(atclient_atkeys_file_is_enrollment_id_str_initialized(&file));
  TEST_ASSERT_TRUE(atclient_atkeys_file_is_self_encryption_key_str_initialized(&file));
  TEST_ASSERT_EQUAL_STRING("c2VsZg==", file.self_encryption_key_str);
  atclient_atkeys_file_free(&file);
}

/* What the Dart SDK writes for keys with no enrollment */
void test_a_file_whose_apkam_fields_are_null_is_read(void) {
  char json[1024];
  atclient_atkeys_file file;
  build(json, sizeof(json), GOOD, ",\"apkamSymmetricKey\":null,\"enrollmentId\":null");
  TEST_ASSERT_EQUAL_INT(0, read_file(json, &file));
  TEST_ASSERT_FALSE(atclient_atkeys_file_is_enrollment_id_str_initialized(&file));
  TEST_ASSERT_FALSE(atclient_atkeys_file_is_apkam_symmetric_key_str_initialized(&file));
  atclient_atkeys_file_free(&file);
}

void test_a_file_with_both_apkam_fields_is_read(void) {
  char json[1024];
  atclient_atkeys_file file;
  build(json, sizeof(json), GOOD, ",\"apkamSymmetricKey\":\"YXBrYW0=\",\"enrollmentId\":\"abc-123\"");
  TEST_ASSERT_EQUAL_INT(0, read_file(json, &file));
  TEST_ASSERT_TRUE(atclient_atkeys_file_is_enrollment_id_str_initialized(&file));
  TEST_ASSERT_EQUAL_STRING("abc-123", file.enrollment_id_str);
  TEST_ASSERT_TRUE(atclient_atkeys_file_is_apkam_symmetric_key_str_initialized(&file));
  TEST_ASSERT_EQUAL_STRING("YXBrYW0=", file.apkam_symmetric_key_str);
  atclient_atkeys_file_free(&file);
}

void test_apkam_fields_that_are_not_strings_are_passed_over(void) {
  char json[1024];
  atclient_atkeys_file file;
  build(json, sizeof(json), GOOD, ",\"apkamSymmetricKey\":7,\"enrollmentId\":{\"id\":\"abc\"}");
  TEST_ASSERT_EQUAL_INT(0, read_file(json, &file));
  TEST_ASSERT_FALSE(atclient_atkeys_file_is_enrollment_id_str_initialized(&file));
  TEST_ASSERT_FALSE(atclient_atkeys_file_is_apkam_symmetric_key_str_initialized(&file));
  atclient_atkeys_file_free(&file);
}

/* Each required field in turn left out, null, a number and a list */
void test_a_file_with_a_bad_required_field_is_refused(void) {
  const char *bad_values[] = {NULL, "null", "42", "[\"a\"]"};
  const char *bad_names[] = {"left out", "null", "a number", "a list"};
  char json[1024];
  atclient_atkeys_file file;
  for (int field = 0; field < 5; field++) {
    for (int bad = 0; bad < 4; bad++) {
      const char *required[5];
      memcpy(required, GOOD, sizeof(required));
      required[field] = bad_values[bad];
      build(json, sizeof(json), required, "");
      char what[96];
      snprintf(what, sizeof(what), "required field %d is %s", field, bad_names[bad]);
      int ret = read_file(json, &file);
      atclient_atkeys_file_free(&file);
      TEST_ASSERT_NOT_EQUAL_MESSAGE(0, ret, what);
    }
  }
}

void test_text_that_is_not_json_is_refused(void) {
  atclient_atkeys_file file;
  TEST_ASSERT_NOT_EQUAL(0, read_file("not json", &file));
  atclient_atkeys_file_free(&file);
}

/* ── main ────────────────────────────────────────────────────────────────── */
int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_file_with_neither_apkam_field_is_read);
  RUN_TEST(test_a_file_whose_apkam_fields_are_null_is_read);
  RUN_TEST(test_a_file_with_both_apkam_fields_is_read);
  RUN_TEST(test_apkam_fields_that_are_not_strings_are_passed_over);
  RUN_TEST(test_a_file_with_a_bad_required_field_is_refused);
  RUN_TEST(test_text_that_is_not_json_is_refused);
  return UNITY_END();
}
