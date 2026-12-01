#include "test_common.hpp"

#include <limits>
#include <random>
#include <string>

using namespace chjson;

static void test_integer_boundaries() {
  {
    auto r = parse("0");
    CHJSON_CHECK(!r.err);
    CHJSON_CHECK(r.doc.root().is_number());
    CHJSON_CHECK(r.doc.root().is_int());
    CHJSON_CHECK(r.doc.root().as_int() == 0);
  }
  {
    auto r = parse("-0");
    CHJSON_CHECK(!r.err);
    CHJSON_CHECK(r.doc.root().is_number());
    CHJSON_CHECK(r.doc.root().is_int());
    CHJSON_CHECK(r.doc.root().as_int() == 0);
    // Note: negative-zero is canonicalized for integer storage.
    CHJSON_CHECK(dump(r.doc.root()) == "0");
  }
  {
    auto r = parse("9223372036854775807");
    CHJSON_CHECK(!r.err);
    CHJSON_CHECK(r.doc.root().is_int());
    CHJSON_CHECK(r.doc.root().as_int() == (std::numeric_limits<std::int64_t>::max)());
  }
  {
    auto r = parse("-9223372036854775808");
    CHJSON_CHECK(!r.err);
    CHJSON_CHECK(r.doc.root().is_int());
    CHJSON_CHECK(r.doc.root().as_int() == (std::numeric_limits<std::int64_t>::min)());
  }
  {
    // One above int64 max: should parse as non-int number token (raw preserved).
    const std::string token = "9223372036854775808";
    auto r = parse(token);
    CHJSON_CHECK(!r.err);
    CHJSON_CHECK(r.doc.root().is_number());
    CHJSON_CHECK(!r.doc.root().is_int());
    CHJSON_CHECK(dump(r.doc.root()) == token);
    (void)r.doc.root().as_double();
  }
}

static void test_fraction_and_exponent_tokens_preserved() {
  const char* cases[] = {
      "1.25",
      "0.0",
      "10.000",
      "1e10",
      "1E+10",
      "1e-10",
      "-3.14159e-2",
  };
  for (const char* token : cases) {
    auto r = parse(token);
    CHJSON_CHECK(!r.err);
    CHJSON_CHECK(r.doc.root().is_number());
    CHJSON_CHECK(!r.doc.root().is_int());
    CHJSON_CHECK(dump(r.doc.root()) == std::string(token));
    (void)r.doc.root().as_double();
  }
}

static void test_invalid_numbers() {
  const char* bad[] = {
      "",
      "-",
      "+1",
      "00",
      "01",
      "-01",
      "1.",
      ".1",
      "1e",
      "1e+",
      "1e-",
      "--1",
      "0x10",
      "NaN",
      "Infinity",
  };
  for (const char* s : bad) {
    auto r = parse(s);
    CHJSON_CHECK(r.err);
  }
}

static void test_programmatic_nan_inf_dump_throws() {
  {
    value v = value::number(std::numeric_limits<double>::quiet_NaN());
    CHJSON_EXPECT_THROW(dump(v));
  }
  {
    value v = value::number(std::numeric_limits<double>::infinity());
    CHJSON_EXPECT_THROW(dump(v));
  }
}

static void test_integer_output() {
  auto check = [](std::int64_t n) {
    char buffer[32];
    const auto end = std::to_chars(buffer, buffer + sizeof(buffer), n);
    const std::string expected(buffer, end.ptr);
    std::string appended = "prefix";
    dump_to(appended, sv_value::integer(n));
    CHJSON_CHECK(appended == "prefix" + expected);
    CHJSON_CHECK(dump(value::integer(n)) == expected);
  };
  check((std::numeric_limits<std::int64_t>::min)());
  check((std::numeric_limits<std::int64_t>::max)());
  for (std::int64_t power = 1; ; power *= 10) {
    for (int delta = -1; delta <= 1; ++delta) {
      check(power + delta);
      check(-power + delta);
    }
    if (power > (std::numeric_limits<std::int64_t>::max)() / 10) break;
  }
  std::mt19937_64 rng(3617);
  std::uniform_int_distribution<std::int64_t> values(
      (std::numeric_limits<std::int64_t>::min)(), (std::numeric_limits<std::int64_t>::max)());
  for (int i = 0; i < 2000; ++i) check(values(rng));
}

void test_numbers() {
  test_integer_boundaries();
  test_integer_output();
  test_fraction_and_exponent_tokens_preserved();
  test_invalid_numbers();
  test_programmatic_nan_inf_dump_throws();
}
