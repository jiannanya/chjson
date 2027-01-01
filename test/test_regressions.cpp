#include "test_common.hpp"

#include <cfenv>
#include <clocale>
#include <future>
#include <thread>
#include <vector>

using namespace chjson;

static void check_modes(std::string_view json, bool valid, parse_options opt = {}) {
  auto dom = parse(json, opt);
  auto view = parse_view(json, opt);
  auto owning = parse_owning_view(json, opt);
  auto insitu = parse_in_situ(std::string(json), opt);
  auto legacy = parse_value(json, opt);
  if (static_cast<bool>(dom.err) == valid || static_cast<bool>(view.err) == valid ||
      static_cast<bool>(owning.err) == valid || static_cast<bool>(insitu.err) == valid ||
      static_cast<bool>(legacy.err) == valid) {
    std::cerr << "mode mismatch for " << json << " codes=" << int(dom.err.code) << ','
              << int(view.err.code) << ',' << int(owning.err.code) << ',' << int(insitu.err.code)
              << ',' << int(legacy.err.code) << '\n';
    CHJSON_CHECK(false);
  }
  if (valid) {
    const auto canonical = dump(legacy.val);
    CHJSON_CHECK(dump(dom.doc.root()) == canonical);
    CHJSON_CHECK(dump(view.doc.root()) == canonical);
    CHJSON_CHECK(dump(owning.doc.root()) == canonical);
    CHJSON_CHECK(dump(insitu.doc.root()) == canonical);
  }
}

static void test_utf8_and_boundaries() {
  const std::vector<std::string> valid = {"\xC2\x80", "\xDF\xBF", "\xE0\xA0\x80",
      // Leads handled by the three-byte fast path (E1..EC, EE, EF).
      "\xE1\x80\x80", "\xE4\xBD\xA0", "\xEC\xBF\xBF", "\xEE\x80\x80",
      "\xE4\xBD\xA0\xF0\x9F\x98\x80" "a" "\xE4\xBD\xA0",
      "\xED\x9F\xBF", "\xEF\xBF\xBF", "\xF0\x90\x80\x80", "\xF4\x8F\xBF\xBF"};
  const std::vector<std::string> invalid = {"\x80", "\xC0\x80", "\xC1\xBF", "\xC2",
      "\xE0\x80\x80", "\xED\xA0\x80", "\xF0\x80\x80\x80", "\xF4\x90\x80\x80",
      // Truncated or non-continuation bytes inside the three-byte fast path.
      "\xE1\x80", "\xE1\x41\x80", "\xE1\x80\x41", "\xEE\x80", "\xEF\x20\x20",
      "\xE4\xBD\xA0\xF0\x80\x80\x80",
      "\xF5\x80\x80\x80", "\xFF", "\xE2\x82", "\xC2\x20"};
  for (std::size_t prefix = 0; prefix != 33; ++prefix) {
    const std::string padding(prefix, 'a');
    for (const auto& bytes : valid) {
      check_modes('"' + padding + bytes + '"', true);
      check_modes("\"\\n" + padding + bytes + "\\t\"", true);
      check_modes("{\"" + padding + bytes + "\":0}", true);
    }
    for (const auto& bytes : invalid) {
      check_modes('"' + padding + bytes + '"', false);
      check_modes("\"\\n" + padding + bytes + '"', false);
      check_modes("{\"" + padding + bytes + "\":0}", false);
    }
    // No readable padding or terminating NUL is part of the supplied view.
    auto text = std::make_unique<char[]>(prefix + 1);
    text[0] = '"';
    std::fill_n(text.get() + 1, prefix, 'x');
    check_modes(std::string_view(text.get(), prefix + 1), false);
  }
  check_modes(std::string_view{}, false);
  check_modes("\"ok\" \xFF", true, {256, false});
}

static void test_document_moves_and_reuse() {
  for (std::size_t n = 1; n <= 17; ++n) {
    document doc;
    std::string original = "abcdefghijklmnopq";
    original.resize(n);
    doc.assign_buffer(original);
    doc.assign_buffer(doc.buffer());
    CHJSON_CHECK(doc.buffer() == original);
    // The overlapping view includes the old string terminator.
    doc.assign_buffer(std::string_view(doc.buffer().data() + 1, n));
    CHJSON_CHECK(doc.buffer() == original.substr(1) + char(0));
  }
  CHJSON_CHECK(sv_value("text").is_string());
  CHJSON_CHECK(sv_value("text").as_string_view() == "text");
  CHJSON_CHECK(sv_value(nullptr).is_null());
  for (const char* json : {"\"x\"", "{\"k\":\"v\"}", "[\"a\",1.25]", "[1,2,3]"}) {
    auto parsed = parse_in_situ(std::string(json));
    CHJSON_CHECK(!parsed.err);
    const std::string expected = dump(parsed.doc.root());
    document moved(std::move(parsed.doc));
    CHJSON_CHECK(parsed.doc.root().is_null());
    parsed.doc.assign_buffer(std::string(200, 'z'));
    CHJSON_CHECK(dump(moved.root()) == expected);
    document target;
    target = std::move(moved);
    moved.assign_buffer(std::string(200, 'q'));
    CHJSON_CHECK(dump(target.root()) == expected);
    CHJSON_CHECK(!parse_in_situ_into(target, target.buffer()));
    CHJSON_CHECK(dump(target.root()) == expected);
    target.reset();
    CHJSON_CHECK(target.root().is_null() && target.buffer().empty());
    CHJSON_CHECK(target.arena().bytes_committed() == 0);
    CHJSON_CHECK(!parse_in_situ_into(target, "[true]"));
  }
  std::vector<document> documents;
  for (int i = 0; i < 100; ++i) documents.push_back(parse_or_throw("{\"k\":\"v\"}"));
  release_thread_caches();
  for (const auto& doc : documents) CHJSON_CHECK(doc.root().find("k")->as_string_view() == "v");
}

static void test_memory_and_capacity() {
  release_thread_caches();
  for (const char* text : {"null", "42", "[]", "{}"}) {
    auto result = parse(text);
    CHJSON_CHECK(!result.err);
    CHJSON_CHECK(result.doc.arena().bytes_used() == 0);
  }
  view_document doc;
  CHJSON_CHECK(!parse_view_into(doc, "[1,2,3,4]"));
  CHJSON_CHECK(doc.arena().bytes_committed() <= 4096);
  doc.clear();
  auto array = sv_value::make_array(doc.resource());
  array.array_reserve(doc.resource(), 4, &doc.arena());
  auto* before = array.u.a.data;
  array.array_reserve(doc.resource(), 16, &doc.arena());
  CHJSON_CHECK(before == array.u.a.data);
  for (int i = 0; i != 4096; ++i) array.array_push_back(doc.resource(), sv_value::integer(i));
  for (int i = 0; i != 4096; ++i) CHJSON_CHECK(array.as_array()[i].as_int() == i);
  CHJSON_CHECK(sv_value::make_array(doc.resource()).as_array().begin() ==
               sv_value::make_array(doc.resource()).as_array().end());
  CHJSON_EXPECT_THROW(doc.resource()->allocate((std::numeric_limits<std::size_t>::max)(), 64));
  CHJSON_EXPECT_THROW(detail::chjson_allocate_n<sv_value>((std::numeric_limits<std::size_t>::max)()));
  CHJSON_EXPECT_THROW(detail::chjson_allocate((std::numeric_limits<std::size_t>::max)(), 64));
  auto large = parse(std::string("[\"") + std::string(1024 * 1024, 'x') + "\"]");
  CHJSON_CHECK(!large.err);
  CHJSON_CHECK(dump(large.doc.root()).size() > 1024 * 1024);
  const auto small = dump(sv_value(nullptr));
  CHJSON_CHECK(small == "null" && small.capacity() < 1024);
  release_thread_caches();
}

static void test_numeric_modes_and_locale() {
  for (const char* text : {"[1.00,1E+10,9223372036854775808,1e9999,1e-9999]",
                           "[0,1.2300,{\"n\":10.00}]", "{\"n\":-0.0}"}) check_modes(text, true);
  const std::string original = std::setlocale(LC_NUMERIC, nullptr);
  bool selected = false;
  for (const char* locale : {"de_DE.UTF-8", "German_Germany.1252", "de-DE", "fr_FR.UTF-8"}) {
    if (std::setlocale(LC_NUMERIC, locale)) { selected = true; break; }
  }
  if (selected) {
    CHJSON_CHECK(detail::parse_double("1.25") == 1.25);
    CHJSON_CHECK(detail::strtod_c_locale("1.25") == 1.25);
    CHJSON_CHECK(std::isinf(detail::parse_double("1e9999")));
    CHJSON_CHECK(detail::parse_double("1e-9999") == 0.0);
    CHJSON_CHECK(dump(value::number(1.25)) == "1.25");
  }
  std::setlocale(LC_NUMERIC, original.c_str());
  for (std::size_t depth = 0; depth != 5; ++depth) {
    check_modes("0", depth > 0, {depth, true});
    check_modes("[0]", depth > 1, {depth, true});
    check_modes("[[0]]", depth > 2, {depth, true});
    check_modes("{\"a\":0}", depth > 1, {depth, true});
  }
}

static void test_original_error_positions() {
  for (const char* text : {"{\"a\":\"\\n\",\"b\":01}", "[\"\\u000Aabc\",\n01]",
                           "[\"\\n\\u4F60\\u597D\",\n01]", "[\"\\nabc\\v\"]",
                           "[\"\\nabc\\u12G4\"]", "[\"\\nabc\n\"]",
                           "\"\\nabc", "\n\"\\u000Aabc", "\n  \"\\n\\n\\u000Aabc",
                           "\"\\nabc\\"}) {
    const auto reference = parse_view(text).err;
    const auto insitu = parse_in_situ(std::string(text)).err;
    CHJSON_CHECK(reference && insitu);
    CHJSON_CHECK(insitu.offset == reference.offset);
    CHJSON_CHECK(insitu.line == reference.line);
    CHJSON_CHECK(insitu.column == reference.column);
  }
}

static void test_error_after_long_line() {
  for (std::size_t tail : {0u, 7u, 8u, 9u, 63u, 64u, 65u, 4099u}) {
    for (std::size_t prefix : {0u, 1u, 7u, 8u, 64u}) {
      std::string json(prefix, ' ');
      json += "\r\n";
      json.append(tail, ' ');
      json += '?';
      const auto err = parse_view(json).err;
      CHJSON_CHECK(err.code == error_code::invalid_value);
      CHJSON_CHECK(err.offset == json.size() - 1 && err.line == 2 && err.column == tail + 1);
    }
  }
}

static void test_parallel_and_deep_dump() {
  std::string json = "[";
  constexpr int count = 320;
  for (int i = 0; i < count; ++i) {
    if (i) json += ',';
    json += "{\"id\":" + std::to_string(i) + ",\"text\":\"" + std::string(4096, 'x') + "\"}";
  }
  json += ']';
  check_modes(json, true);
  check_modes(json, false, {0, true});
  check_modes(json, false, {1, true});
  std::string bad_utf8 = json;
  bad_utf8[bad_utf8.find(std::string(32, 'x')) + 7] = static_cast<char>(0xFF);
  check_modes(bad_utf8, false);
  check_modes(json + " trailing", true, {256, false});
  auto malformed = json;
  malformed.insert(malformed.find(",\"text\""), " true");
  check_modes(malformed, false, {256, false});
  for (int repeat = 0; repeat < 3; ++repeat) {
    auto result = parse(json);
    CHJSON_CHECK(!result.err);
    const auto memory = result.doc.memory_usage();
    CHJSON_CHECK(memory.arena_used == result.doc.arena().bytes_used());
    CHJSON_CHECK(memory.arena_capacity == result.doc.arena().bytes_committed());
    CHJSON_CHECK(memory.input_capacity >= result.doc.buffer().size());
    CHJSON_CHECK(memory.parallel_capacity <= CHJSON_TLS_PARSE_MT_BACKING_MAX);
    CHJSON_CHECK((memory.parallel_capacity == 0) == (memory.parallel_resource_bytes == 0));
    for (bool pretty : {false, true}) {
      std::string serial;
      dump_to(serial, result.doc.root(), pretty);
      CHJSON_CHECK(dump_mt(result.doc.root(), {pretty, 4, 1, 1}) == serial);
    }
    if (repeat == 2) {
      result.doc.reset();
      const auto empty = result.doc.memory_usage();
      CHJSON_CHECK(result.doc.root().is_null() && empty.arena_capacity == 0);
      CHJSON_CHECK(empty.parallel_capacity == 0 && empty.parallel_resource_bytes == 0);
      CHJSON_CHECK(!parse_in_situ_into(result.doc, "[1]"));
    }
  }
  std::vector<std::string_view> inputs(64, "{\"k\":\"v\"}");
  inputs[31] = "[1,]";
  std::vector<document_parse_result> results(inputs.size());
  parse_many_into(results.data(), inputs.data(), inputs.size(), {{}, 4});
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    CHJSON_CHECK(static_cast<bool>(results[i].err) == (i == 31));
    if (i != 31) CHJSON_CHECK(results[i].doc.root().find("k")->as_string_view() == "v");
  }
  inputs.assign(4, json);
  parse_many_into(results.data(), inputs.data(), inputs.size(), {{}, 4});
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    CHJSON_CHECK(!results[i].err);
    CHJSON_CHECK(results[i].doc.root().as_array().size() == count);
  }
  // Exceptions in an early worker must not leave other workers using dead captures.
  value::array invalid(2048, value(std::string(512, 'x')));
  invalid[0] = value::number(std::numeric_limits<double>::infinity());
  value legacy(std::move(invalid));
  document doc;
  doc.root() = sv_value::make_array(doc.resource());
  doc.root().array_push_back(doc.resource(), sv_value::number(std::numeric_limits<double>::infinity()));
  for (int i = 0; i < 2048; ++i) doc.root().array_push_back(doc.resource(), sv_value(std::string_view("text")));
  for (bool pretty : {false, true}) {
    for (int repeat = 0; repeat != 8; ++repeat) {
      CHJSON_EXPECT_THROW(dump_mt(legacy, {pretty, 4, 1, 1}));
      CHJSON_EXPECT_THROW(dump_mt(doc.root(), {pretty, 4, 1, 1}));
    }
  }
  const std::string deep = std::string(600, '[') + "0" + std::string(600, ']');
  check_modes(deep, true, {1024, true});
  std::string automatic = "[";
  for (int i = 0; i < 1100; ++i) {
    if (i) automatic += ',';
    automatic += '"' + std::string(1024, 'x') + '"';
  }
  automatic += ']';
  auto automatic_dom = parse(automatic);
  auto automatic_legacy = parse_value(automatic);
  CHJSON_CHECK(!automatic_dom.err && !automatic_legacy.err);
  CHJSON_CHECK(dump(automatic_dom.doc.root()) == automatic);
  CHJSON_CHECK(dump(automatic_legacy.val) == automatic);
}

static void test_bulk_strings_and_flat_arrays() {
  const std::string utf8 = "\xE4\xBD\xA0\xE5\xA5\xBD\xF0\x9F\x98\x80";
  std::string unicode;
  for (int i = 0; i < 64; ++i) unicode += utf8;
  for (std::size_t prefix = 0; prefix < 33; ++prefix) {
    const std::string text = '"' + std::string(prefix, 'x') + "\\n" +
        std::string(256, 'a') + unicode + "\\u000A" + std::string(257, 'b') + '"';
    check_modes(text, true);
    check_modes(text.substr(0, text.size() - 1), false);
    auto invalid = text;
    invalid.insert(invalid.size() - 2, 1, static_cast<char>(0xFF));
    check_modes(invalid, false);
    invalid = text;
    invalid.insert(invalid.size() - 2, 1, '\n');
    check_modes(invalid, false);
    const auto original = parse_view(invalid).err;
    const auto decoded = parse_in_situ(invalid).err;
    CHJSON_CHECK(original.offset == decoded.offset && original.line == decoded.line && original.column == decoded.column);
  }
  // Long UTF-8 strings without escapes remain views into the owning buffer,
  // including when the multithreaded parser is selected.
  std::string strings = "[";
  for (int i = 0; i < 320; ++i) {
    if (i) strings += ',';
    strings += '"' + unicode + std::string(4096, 'x') + '"';
  }
  strings += ']';
  auto parsed = parse(strings);
  CHJSON_CHECK(!parsed.err);
  const auto span = parsed.doc.root().as_array()[0].as_string_view();
  CHJSON_CHECK(span == unicode + std::string(4096, 'x'));
  const auto begin = reinterpret_cast<std::uintptr_t>(parsed.doc.buffer().data());
  const auto address = reinterpret_cast<std::uintptr_t>(span.data());
  CHJSON_CHECK(address >= begin && address - begin < parsed.doc.buffer().size());

  std::string ints = "[", floats = "[";
  for (int i = 0; i < 4096; ++i) {
    if (i) { ints += ','; floats += ','; }
    ints += std::to_string(i);
    floats += "1.23456789e-10";
  }
  ints += ']'; floats += ']';
  for (const auto& text : {ints, floats}) {
    check_modes(text, true);
    // Exercise separators, nested values, trailing input and incomplete tokens
    // near every SIMD lane. Sizing must not replace syntax validation.
    for (std::size_t offset = 1; offset <= 32; ++offset) {
      auto nested = text;
      nested.insert(nested.find(',', offset) + 1, "[1,{\"x\":2}],");
      check_modes(nested, true);
    }
    check_modes(text + " junk", true, {256, false});
    check_modes(text.substr(0, text.size() - 1) + ",]", false);
    check_modes(text.substr(0, text.size() - 1), false);
  }
  release_thread_caches();
  auto integer_doc = parse(ints);
  CHJSON_CHECK(!integer_doc.err);
  CHJSON_CHECK(integer_doc.doc.arena().bytes_committed() <= 4096 * sizeof(sv_value) + 1024);
  release_thread_caches();
  auto float_doc = parse(floats);
  CHJSON_CHECK(!float_doc.err);
  CHJSON_CHECK(float_doc.doc.arena().bytes_committed() <= 4096 * sizeof(sv_value) + floats.size() + 1024);

  // Escaped quotes do not terminate the first-string sizing probe. Even runs
  // of backslashes before a closing quote do terminate it.
  for (const char* ending : {"", "\\\\", "\\\\\\\\"}) {
    std::string text = "[";
    for (int i = 0; i < 320; ++i) {
      if (i) text += ',';
      text += "\"\\\"";
      for (int j = 0; j < 64; ++j) text += "\\n\\\"\\\\";
      text += ending;
      text += '"';
    }
    text += ']';
    check_modes(text, true);
    release_thread_caches();
    auto dense = parse(text);
    CHJSON_CHECK(!dense.err && dense.doc.root().as_array().size() == 320);
    // Forced-small MT slices may leave unused retry bookkeeping blocks.
    // Check the live storage independently of those intentionally retained blocks.
    dense.doc.arena().release_unused_blocks();
    CHJSON_CHECK(dense.doc.arena().bytes_committed() <= 320 * sizeof(sv_value) + 1024);
    auto serial = parse_in_situ(text);
    CHJSON_CHECK(!serial.err && serial.doc.arena().bytes_committed() <= 320 * sizeof(sv_value) + 1024);
    CHJSON_CHECK(dump(dense.doc.root()) == dump(serial.doc.root()));
  }
}

static void test_primitive_arrays() {
  std::string prefix = "[";
  for (int j = 0; j < 1024; ++j) prefix += "true,false,null,";
  const std::string literals = prefix + "false]";
  check_modes(literals, true);
  for (const char* last : {"null]", "true]", "false]"}) {
    const auto input = prefix + last;
    auto parsed = parse_view(input);
    CHJSON_CHECK(!parsed.err && dump(parsed.doc.root()) == input);
    check_modes(input + " \t\n", true);
    for (std::size_t j = prefix.size(); j < input.size(); ++j) {
      auto bad = input;
      bad[j] = 'X';
      check_modes(bad, false);
    }
  }
  check_modes(literals, false, {1, true});
  check_modes(literals + " trailing", false);
  check_modes(literals + " trailing", true, {2, false});
  release_thread_caches();
  const auto result = parse(literals);
  CHJSON_CHECK(!result.err && result.doc.root().as_array().size() == 3073);
  CHJSON_CHECK(result.doc.arena().bytes_used() == 3073 * sizeof(sv_value));
  CHJSON_CHECK(result.doc.arena().bytes_committed() <= 3073 * sizeof(sv_value) + 1024);

  // Exercise both the fast prefix and the ordinary parser after it stops.
  const std::string tail = "\n -9223372036854775808,9223372036854775808,0.00,-1.25e+4,"
                           "1234567890123456789012345678901234567890, true ]";
  check_modes(prefix + tail, true);
  auto legacy = parse_value(prefix + tail);
  CHJSON_CHECK(!legacy.err && legacy.val.as_array().size() == 3078);
  CHJSON_CHECK(dump(legacy.val) == prefix + "-9223372036854775808,9223372036854775808,0.00,-1.25e+4,"
                                          "1234567890123456789012345678901234567890,true]");
  check_modes(prefix + R"({"k":[true,"x"]}])", true);
  for (const char* ending : {"]", "fals]", "false,]", "00]", "-]", "1.]", "1e+]", "1 2]", "null"}) {
    const auto text = prefix + "\n " + ending;
    check_modes(text, false);
    const auto parsed = parse_value(text);
    CHJSON_CHECK(parsed.err.line == 2 && parsed.err.offset >= prefix.size() + 2);
  }
}

static void test_escape_dump_spans() {
  const char* escapes[] = {"\\u0000", "\\u0001", "\\u0002", "\\u0003", "\\u0004", "\\u0005", "\\u0006", "\\u0007",
      "\\b", "\\t", "\\n", "\\u000B", "\\f", "\\r", "\\u000E", "\\u000F",
      "\\u0010", "\\u0011", "\\u0012", "\\u0013", "\\u0014", "\\u0015", "\\u0016", "\\u0017",
      "\\u0018", "\\u0019", "\\u001A", "\\u001B", "\\u001C", "\\u001D", "\\u001E", "\\u001F"};
  const std::string suffix = std::string(513, 'x') + "\xE4\xBD\xA0\xF0\x9F\x98\x80";
  for (std::size_t prefix = 0; prefix <= 32; ++prefix) {
    std::string raw(prefix, 'a'), escaped = raw;
    for (unsigned c = 0; c < 32; ++c) { raw += static_cast<char>(c); escaped += escapes[c]; }
    raw += "\"\\\"\\";
    escaped += "\\\"\\\\\\\"\\\\";
    raw += suffix;
    escaped += suffix;
    for (bool pretty : {false, true}) {
      const std::string expected = '"' + escaped + '"';
      CHJSON_CHECK(dump(sv_value(std::string_view(raw)), pretty) == expected);
      CHJSON_CHECK(dump(value(raw), pretty) == expected);
      std::string appended = "prefix:";
      dump_to(appended, sv_value(std::string_view(raw)), pretty);
      CHJSON_CHECK(appended == "prefix:" + expected);
      auto parsed = parse(expected);
      CHJSON_CHECK(!parsed.err && parsed.doc.root().as_string_view() == raw);
      check_modes("{" + expected + ":" + expected + "}", true);
    }
  }
  for (std::size_t n = 0; n <= 17; ++n) {
    for (unsigned c = 0; c < 32; ++c) {
      std::string raw(n, static_cast<char>(c));
      std::string expected = "\"";
      for (std::size_t j = 0; j < n; ++j) expected += escapes[c];
      expected += '"';
      CHJSON_CHECK(dump(sv_value(std::string_view(raw))) == expected);
    }
  }
  // Plain and numeric views end exactly at the allocation boundary.
  for (std::size_t n = 3; n <= 33; ++n) {
    auto data = std::make_unique<char[]>(n);
    std::fill_n(data.get(), n, 'x');
    const std::string_view text(data.get(), n);
    std::string out = "prefix";
    dump_to(out, sv_value(text));
    CHJSON_CHECK(out == "prefix\"" + std::string(n, 'x') + '"');

    std::fill_n(data.get(), n, '0');
    data[0] = '1';
    data[1] = '.';
    data[n - 1] = '5';
    auto parsed = parse(text);
    CHJSON_CHECK(!parsed.err && dump(parsed.doc.root()) == text);
    CHJSON_CHECK(parsed.doc.root().as_double() == detail::parse_double(text));
  }
  // Each possible escape position, including the overlap of the two end
  // loads, must work with no padding beyond the view or the output prefix.
  for (std::size_t n = 1; n <= 65; ++n) {
    auto data = std::make_unique<char[]>(n);
    std::fill_n(data.get(), n, 'x');
    for (std::size_t pos = 0; pos < n; ++pos) {
      data[pos] = char(1);
      const sv_value text(std::string_view(data.get(), n));
      const auto expected = '"' + std::string(pos, 'x') + "\\u0001" + std::string(n - pos - 1, 'x') + '"';
      std::string appended = "prefix";
      dump_to(appended, text);
      CHJSON_CHECK(appended == "prefix" + expected && dump(text) == expected);
      data[pos] = 'x';
    }
  }
}

static void test_arena_trim_and_diagnostics() {
  pmr::arena_resource arena(64);
  arena.reserve_bytes(64); // An unused head too small for the next allocation.
  auto* live = static_cast<unsigned char*>(arena.allocate(512, 64));
  CHJSON_CHECK(reinterpret_cast<std::uintptr_t>(live) % 64 == 0);
  std::fill_n(live, 512, static_cast<unsigned char>(0xAB));
  arena.reserve_bytes(arena.bytes_committed() + 4096); // An unused tail.
  const auto before = arena.bytes_committed();
  const auto used = arena.bytes_used();
  const auto released = arena.release_unused_blocks();
  CHJSON_CHECK(released >= 4160 && arena.blocks() == 1);
  CHJSON_CHECK(arena.bytes_committed() + released == before && arena.bytes_used() == used);
  CHJSON_CHECK(arena.release_unused_blocks() == 0);
  for (std::size_t i = 0; i < 512; ++i) CHJSON_CHECK(live[i] == 0xAB);
  auto* next = arena.allocate(128, 8);
  CHJSON_CHECK(arena.try_expand(next, 128, 256));
  pmr::arena_resource moved(std::move(arena));
  CHJSON_CHECK(arena.release_unused_blocks() == 0);
  moved.clear();
  const auto all = moved.bytes_committed();
  CHJSON_CHECK(moved.release_unused_blocks() == all && moved.blocks() == 0);
  auto* reused = static_cast<unsigned char*>(moved.allocate(64, 64));
  std::fill_n(reused, 64, static_cast<unsigned char>(0xCD));
  CHJSON_CHECK(reused[63] == 0xCD && reinterpret_cast<std::uintptr_t>(reused) % 64 == 0);

  // A natural-alignment exact reserve must fit without adding a second block.
  pmr::arena_resource exact;
  exact.reserve_bytes(4096 * sizeof(sv_value));
  auto* exact_data = exact.allocate(4096 * sizeof(sv_value), alignof(sv_value));
  CHJSON_CHECK(reinterpret_cast<std::uintptr_t>(exact_data) % alignof(sv_value) == 0);
  CHJSON_CHECK(exact.blocks() == 1);

  document doc;
  doc.reset();
  doc.arena().reserve_bytes(1024);
  (void)doc.arena().allocate(2048, 1);
  doc.arena().reserve_bytes(doc.arena().bytes_committed() + 4096);
  // Only the middle block is live. Both reserved blocks still count as capacity.
  const auto sparse = doc.memory_usage();
  CHJSON_CHECK(doc.arena().blocks() == 3);
  CHJSON_CHECK(sparse.arena_used == 2048 && sparse.arena_capacity == doc.arena().bytes_committed());
  doc.clear();
  const auto cleared = doc.memory_usage();
  CHJSON_CHECK(cleared.arena_used == 0 && cleared.arena_capacity == sparse.arena_capacity);
  CHJSON_CHECK(doc.arena().release_unused_blocks() == sparse.arena_capacity);
  CHJSON_CHECK(doc.memory_usage().arena_capacity == 0);
  CHJSON_CHECK(!parse_in_situ_into(doc, "[1,2]"));
  std::string large = "[0";
  for (int i = 0; i < 10000; ++i) large += ",1";
  large += ']';
  CHJSON_CHECK(!parse_in_situ_into(doc, large));
  CHJSON_CHECK(!parse_in_situ_into(doc, "{\"key\":\"value\"}"));
  const auto retained = doc.memory_usage();
  const auto* root_data = doc.root().u.o.data;
  const auto freed = doc.arena().release_unused_blocks();
  CHJSON_CHECK(freed > 0 && doc.memory_usage().arena_capacity + freed == retained.arena_capacity);
  CHJSON_CHECK(doc.memory_usage().input_capacity == retained.input_capacity);
  CHJSON_CHECK(doc.root().u.o.data == root_data && doc.root().find("key")->as_string_view() == "value");
  doc.clear();
  CHJSON_CHECK(doc.memory_usage().arena_used == 0);
  CHJSON_CHECK(doc.memory_usage().parallel_capacity == 0 && doc.memory_usage().parallel_resource_bytes == 0);
  doc.reset();
  CHJSON_CHECK(doc.memory_usage().arena_capacity == 0 && doc.buffer().empty());
  CHJSON_CHECK(!parse_in_situ_into(doc, "[true,false,null,1,\"x\",[],{}]"));
  const auto values = doc.root().as_array();
  std::vector<sv_value> copies(values.begin(), values.end());
  CHJSON_CHECK(copies[0].as_bool() && !copies[1].as_bool() && copies[2].is_null());
  CHJSON_CHECK(copies[3].as_double() == 1.0 && copies[3].is_number());
  CHJSON_CHECK(copies[4].is_string() && copies[5].is_array() && copies[6].is_object());
}

static void test_thread_cache_lifetimes() {
  for (int repeat = 0; repeat < 12; ++repeat) {
    auto pending = std::async(std::launch::async, [] {
      std::vector<document> held;
      for (int i = 0; i < 32; ++i) {
        held.push_back(parse_or_throw("{\"key\":\"value\"}"));
        CHJSON_CHECK(!parse(i % 2 ? "null" : "[1,2,3]").err);
      }
      release_thread_caches();
      for (const auto& doc : held) CHJSON_CHECK(doc.root().find("key")->as_string_view() == "value");
      return std::move(held.back());
    });
    document transferred = pending.get(); // The producing thread's TLS has exited.
    release_thread_caches();
    CHJSON_CHECK(transferred.root().find("key")->as_string_view() == "value");
    CHJSON_CHECK(!parse_in_situ_into(transferred, "[\"reused\"]"));
  }
}

static void test_wide_string_object_dump() {
  // Exercise the first member, both sides of a staging-buffer flush, and the
  // final member as transitions from plain strings to the general writer.
  for (unsigned width : {64u, 128u, 129u}) {
    for (unsigned stop : {0u, 1u, 7u, 8u, 15u, 16u, 63u, 64u}) {
      for (const char* special : {R"("escaped\nkey":"v")", R"("k":"v\t")",
                                  R"("nested":[{},1])", R"("k":null)"}) {
        std::string json = "{";
        for (unsigned i = 0; i < 64; ++i) {
          if (i) json += ',';
          if (i == stop) json += special;
          else {
            json += '"' + std::string(i % 33, 'k') + R"(":")";
            json += std::string(i % 2 ? width : 0, 'x') + '"';
          }
        }
        json += '}';
        auto result = parse(json);
        CHJSON_CHECK(!result.err);
        std::string out = "prefix";
        dump_to(out, result.doc.root());
        CHJSON_CHECK(out == "prefix" + json && dump(result.doc.root()) == json);
      }
    }
  }
}

static void test_dump_resume_and_escape_batches() {
  for (std::size_t nested = 0; nested < 8; ++nested) {
    std::string array = "[", object = "{";
    for (std::size_t i = 0; i < 8; ++i) {
      if (i) { array += ','; object += ','; }
      const std::string value = i == nested ? "{\"k\":[1,{\"s\":\"x\\n\"}]}" : "{\"k\":123}";
      array += value;
      object += '"' + std::to_string(i) + "\":" + (i == nested ? value : "123");
    }
    array += ']'; object += '}';
    for (const auto& json : {array, object}) {
      check_modes(json, true);
      auto parsed = parse(json);
      std::string output = "prefix:";
      dump_to(output, parsed.doc.root());
      CHJSON_CHECK(output == "prefix:" + json);
    }
  }
  for (std::size_t length : {1u, 2u, 41u, 42u, 43u, 125u, 126u, 127u, 128u, 255u, 256u, 513u}) {
    for (unsigned char byte = 0; byte < 32; ++byte) {
      std::string input(length, static_cast<char>(byte));
      input += "ordinary UTF-8: \xE4\xBD\xA0\xE5\xA5\xBD";
      input.append(length, '"');
      input.append(length, '\\');
      const auto encoded = dump(sv_value(std::string_view(input)));
      auto parsed = parse(encoded);
      CHJSON_CHECK(!parsed.err && parsed.doc.root().as_string_view() == input);
      CHJSON_CHECK(dump(value(input)) == encoded);
    }
  }
  for (std::size_t digits : {1024u, 1032u, 2048u}) {
    auto storage = std::make_unique<char[]>(digits + 1);
    storage[0] = '[';
    std::fill_n(storage.get() + 1, digits, '1');
    check_modes({storage.get(), digits + 1}, false);
  }
}

static void test_short_number_grammar() {
  // Differential grammar coverage against the general parser, with an exact
  // unpadded allocation and a nonzero cursor. Include malformed float suffixes
  // and valid numeric prefixes followed by junk (require_eof is a caller choice).
  auto compare = [](std::string_view text) {
    const std::size_t size = text.size() + 2;
    auto input = std::make_unique<char[]>(size);
    input[0] = input[1] = 'x';
    std::copy(text.begin(), text.end(), input.get() + 2);
    for (bool eager : {false, true}) {
      std::size_t fast_pos = 2, general_pos = 2;
      detail::number_value fast, general;
      const bool fast_ok = detail::parse_number(input.get(), size, fast_pos, fast, eager);
      const bool general_ok = detail::parse_number_general(input.get(), size, general_pos, general, eager);
      CHJSON_CHECK(fast_ok == general_ok && fast_pos == general_pos);
      if (!fast_ok) continue;
      CHJSON_CHECK(fast.is_int == general.is_int);
      if (fast.is_int) CHJSON_CHECK(fast.i == general.i);
      else if (eager) CHJSON_CHECK(fast.d == general.d);
    }
  };
  constexpr char alphabet[] = "01-+.eE2x";
  for (std::size_t length = 0, count = 1; length <= 4; ++length, count *= 9) {
    for (std::size_t pattern = 0; pattern < count; ++pattern) {
      std::string text(length, '0');
      std::size_t digits = pattern;
      for (char& c : text) { c = alphabet[digits % 9]; digits /= 9; }
      compare(text);
    }
  }
  for (const char* token : {"-0", "1234567", "12345678", "-12345678", "123456789",
                            "999999999999999999", "9999999999999999999", "-99999999999999999",
                            "0.1234567890123456", "1234567890123456e+", "-0.00", "1.25", "-1.2e+3", "0.1e-99", "1.23456789",
                            "1.23456e", "1.2345e+", "01", "-01", "1e+", "1.", "-"}) {
    for (const char* suffix : {"", " ", ",", "garbage", "\n\t"}) compare(std::string(token) + suffix);
  }
  for (const char* token : {"0", "-0", "-1", "12345678", "123456789", "1.25", "-1.2e+3"}) {
    check_modes(token, true);
    check_modes(std::string(" \n") + token + "\t", true);
    check_modes(std::string(token) + "x", false);
    check_modes(std::string(token) + "x", true, {256, false});
    // Reusing legacy number storage must release an old heap token and update
    // lazy-double state, including after switching from a float to an integer.
    for (bool eager : {false, true}) {
      detail::owned_number_value fast, general;
      fast.set_raw(std::string(80, '9'));
      general.set_raw(std::string(80, '9'));
      fast.has_double = general.has_double = true;
      std::size_t fast_pos = 0, general_pos = 0;
      CHJSON_CHECK(detail::parse_number(token, std::strlen(token), fast_pos, fast, eager));
      CHJSON_CHECK(detail::parse_number_general(token, std::strlen(token), general_pos, general, eager));
      CHJSON_CHECK(fast_pos == general_pos && fast.is_int == general.is_int);
      CHJSON_CHECK(fast.raw_token() == general.raw_token() && fast.has_double == general.has_double);
      if (fast.is_int) CHJSON_CHECK(fast.i == general.i);
      else if (eager) CHJSON_CHECK(fast.d == general.d);
    }
  }
}

static void test_adjacent_readonly_escapes() {
  for (unsigned count = 0; count <= 17; ++count) {
    std::string escaped = R"(")";
    for (unsigned i = 0; i < count; ++i) escaped += i % 3 ? R"(\n)" : R"(\\)";
    for (const char* suffix : {R"(\u000A\u0041")", R"(\uD83D\uDE00")", "tail\""}) {
      const auto text = "[\n " + escaped + suffix + ",?]";
      const auto serial = parse_in_situ(text);
      CHJSON_CHECK(serial.err && serial.err.offset == text.find('?'));
      CHJSON_CHECK(serial.err.line == 2 && serial.err.column == text.find('?') - 1);
      check_modes(escaped + suffix, true);
    }
    check_modes(escaped + R"(\z")", false);
    check_modes(escaped + R"(\uD800\u0041")", false);
  }
  std::string run = R"(\u0041\u0000\uD83D\uDE00\u4F60\u0061\u0022)";
  check_modes('"' + run + '"', true);
  for (std::size_t i = 0; i < run.size(); ++i) {
    if (i % 6 < 2) continue;
    auto invalid = run;
    invalid[i] = 'G';
    check_modes('"' + invalid + '"', false);
    check_modes('"' + run.substr(0, i), false);
  }
  for (std::size_t n = 0; n <= 33; ++n) {
    const std::string prefix = "{\"" + std::string(n, 'k');
    check_modes(prefix + "\":123456789}", true);
    check_modes(prefix + "\" \n :0}", true);
    check_modes(prefix + "\\u0041\":0}", true);
    check_modes(prefix + "\xff\":0}", false);
    check_modes(prefix + "\"!", false);
  }
  for (std::size_t n : {0u, 1u, 7u, 15u, 16u, 17u}) {
    const std::string token = "\"" + std::string(n, 'x') + "\"";
    check_modes("  " + token, true);
    check_modes(token + "\"\"", false);
    check_modes(token + "\"\"", true, {1, false});
    check_modes(token, false, {0, false});
    auto source = token;
    auto owned = parse_owning_view(source);
    auto borrowed = parse_view(source);
    CHJSON_CHECK(!owned.err && !borrowed.err);
    CHJSON_CHECK(borrowed.doc.root().as_string_view().data() == source.data() + 1);
    source.assign(source.size(), 'z');
    CHJSON_CHECK(owned.doc.root().as_string_view() == std::string(n, 'x'));
  }
  for (const char* text : {"[]", "{}", "[ ]", "{ }"}) {
    check_modes(text, false, {0, true});
    check_modes(text, true, {1, true});
    check_modes(std::string(text) + "x", false);
    check_modes(std::string(text) + "x", true, {1, false});
  }
  for (const char* text : {"[[]]", "[{}]", "{\"k\":[]}", "{\"k\":{}}"}) {
    check_modes(text, false, {1, true});
    check_modes(text, true, {2, true});
  }
  for (const char* text : {"{\"k\":\"v\"}", "{\"k\":\"\\n\\u4f60\"}"}) {
    check_modes(text, false, {1, true});
    check_modes(text, true, {2, true});
    const auto view_error = parse_view(text, {1, true}).err;
    const auto insitu_error = parse_in_situ(text, {1, true}).err;
    CHJSON_CHECK(view_error.code == insitu_error.code && view_error.offset == insitu_error.offset);
  }
  for (const char* text : {"{\"k\":", "{\"k\":\"\\x\"}"}) {
    const auto view_error = parse_view(text, {1, true}).err;
    const auto insitu_error = parse_in_situ(text, {1, true}).err;
    CHJSON_CHECK(view_error.code == error_code::nesting_too_deep);
    CHJSON_CHECK(view_error.code == insitu_error.code && view_error.offset == insitu_error.offset);
    check_modes(text, false, {2, true});
  }
  for (std::size_t prefix : {0u, 1u, 7u, 8u, 15u, 31u, 256u}) {
    const std::string text = '"' + std::string(prefix, 'a') +
        "\\n\\\"\\\\\\u0000\\uD83D\\uDE00\xE4\xBD\xA0\\t\\/\\b\\f\\r\"";
    check_modes(text, true);
    for (std::size_t end = 0; end < text.size(); ++end) {
      auto unpadded = std::make_unique<char[]>(end);
      std::copy_n(text.data(), end, unpadded.get());
      check_modes(std::string_view(unpadded.get(), end), false);
    }
    for (const char* bad : {"\\x", "\\u123", "\\u12xz", "\\uD800", "\\uDC00", "\xFF", "\n"})
      check_modes('"' + std::string(prefix, 'a') + "\\n\\t" + bad + '"', false);
    // Both read-only APIs must retain their ownership contracts after decoding.
    auto view = parse_view(text);
    std::string mutable_input = text;
    auto owning = parse_owning_view(mutable_input);
    CHJSON_CHECK(!view.err && !owning.err);
    mutable_input.assign(mutable_input.size(), 'x');
    CHJSON_CHECK(view.doc.root().as_string_view() == owning.doc.root().as_string_view());
  }
}

// Compact prefixes can end at a malformed token, after a buffer flush, or
// just before a nested value. Compare all public parsers across those exits.
static void test_numeric_array_prefixes() {
  std::string prefix = "[";
  for (unsigned i = 0; i < 130; ++i)
    prefix += i % 2 ? "-9223372036854775808," : "9223372036854775807,";
  // Exercise every scalar/word transition with both signs and keep enough
  // elements for each parser to reserve its compact-array storage.
  std::string widths = "[";
  for (int repeat = 0; repeat < 8; ++repeat) {
    for (int length = 1; length <= 19; ++length) {
      const auto digits = "1" + std::string(length - 1, '9');
      widths += digits + ",-" + digits + ",";
    }
  }
  widths += "0]";
  check_modes(widths, true);
  for (const char* tail : {"-0]", "123456789]", "10000000000000000000]",
                           "1e-9, -0.00]", " [1],true,{\"k\":0}]"}) {
    check_modes(prefix + tail, true);
  }
  for (const char* tail : {"01]", "-]", "+1]", "1.e2]", "1 2]", "]", ""})
    check_modes(prefix + tail, false);
  for (std::size_t length : {510u, 511u, 512u, 513u}) {
    // This raw token may fit at the start of the serializer's staging buffer,
    // require a flush, or be handled by the ordinary writer.
    const auto json = prefix + "1." + std::string(length - 2, '0') + ",[0]]";
    auto r = parse(json);
    CHJSON_CHECK(!r.err);
    std::string out = "prefix";
    dump_to(out, r.doc.root());
    CHJSON_CHECK(out == "prefix" + json);
  }
}

static void test_string_array_prefixes() {
  std::string prefix = "[";
  for (int i = 0; i < 40; ++i) {
    if (i) prefix += ',';
    prefix += '"';
    prefix += std::string(30 + i, 'a');
    if (i % 3 == 0) prefix += R"(\n\"\\)";
    prefix += '"';
  }
  for (const char* tail : {"]", ",\"x\"]", ",{\"nested\":[1]}]", ",[],{},true]"}) {
    auto json = prefix + tail;
    check_modes(json, true);
    auto doc = parse(json);
    std::string out = "prefix";
    dump_to(out, doc.doc.root());
    CHJSON_CHECK(out == "prefix" + json);
  }
}

static void check_decimal_array_rounding() {
  const std::string_view tokens[] = {
      "-0e-22", "0.1", "3.141592653589793", "1.23456789e-10",
      "9007199254740992.0", "-9007199254740993e1", "12345678.01234567",
      "0.000000000000001", "1e-22", "1e+22", "1e+23", "1.2e-003"};
  constexpr std::size_t count = 144;
  constexpr std::size_t formats = sizeof(tokens) / sizeof(tokens[0]);
  std::string json = "[", compact = "[";
  for (std::size_t i = 0; i < count; ++i) {
    if (i) {
      json += ", \t";
      compact += ',';
    }
    // Exercise both a full prefix and a fallback after committed elements.
    const auto token = i < count / 2 ? tokens[i % 4] : tokens[i % formats];
    json += token;
    compact += token;
    if (i % 3 == 0) json += " \r\n";
  }
  json += ']';
  compact += ']';

  const auto check = [&](const sv_value& root) {
    const auto array = root.as_array();
    CHJSON_CHECK(array.size() == count);
    CHJSON_CHECK(dump(root) == compact);
    for (std::size_t i = 0; i < count; ++i) {
      const auto token = i < count / 2 ? tokens[i % 4] : tokens[i % formats];
      const auto expected = detail::parse_double(token);
      const auto actual = array[i].as_double();
      CHJSON_CHECK(actual == expected && std::signbit(actual) == std::signbit(expected));
    }
  };
  const auto eager = parse(json);
  CHJSON_CHECK(!eager.err);
  check(eager.doc.root());
  document backed;
  CHJSON_CHECK(detail::parse_backed_numeric_array(backed, json, 1, json.size() - 1, 1));
  check(backed.root());

  const std::string invalid = json.substr(0, json.size() - 1) + ", \n  1e+]";
  const auto err = parse(invalid).err;
  CHJSON_CHECK(err.code == error_code::invalid_number);
  CHJSON_CHECK(err.offset == invalid.size() - 4 && err.column == 3);
}

static void test_short_float_rounding() {
  const int saved = std::fegetround();
  const int modes[] = {
    saved,
#ifdef FE_TONEAREST
    FE_TONEAREST,
#endif
#ifdef FE_DOWNWARD
    FE_DOWNWARD,
#endif
#ifdef FE_UPWARD
    FE_UPWARD,
#endif
#ifdef FE_TOWARDZERO
    FE_TOWARDZERO,
#endif
  };
  for (const int mode : modes) {
    if (saved < 0 || std::fesetround(mode) != 0) continue;
    for (const char* token : {"-0.0", "-0e+3", "1.25", "1.1", "0.0009765625", "-1.2e+3",
                              "0.00000000001", "1e10", "1e-10", "1e+20", "1e200",
                              "9007199254e10", "9999999999999.5", "123456789012345.0"}) {
      auto result = parse(token);
      CHJSON_CHECK(!result.err && dump(result.doc.root()) == token);
      const auto expected = detail::parse_double(std::string_view(token));
      const auto actual = result.doc.root().as_double();
      CHJSON_CHECK(actual == expected && std::signbit(actual) == std::signbit(expected));
    }
    check_decimal_array_rounding();
  }
  if (saved >= 0) CHJSON_CHECK(std::fesetround(saved) == 0);
}

static void test_numeric_array_partitions() {
  std::string json = "[0.00";
  for (int i = 1; i <= 150; ++i)
    json += "," + std::string(i % 13, ' ') + std::to_string(i) + ".25";
  json += "]";
  auto expected = parse_view(json);
  CHJSON_CHECK(!expected.err);
  for (unsigned workers : {1u, 2u, 3u, 8u, 16u}) {
    document doc;
    CHJSON_CHECK(detail::parse_backed_numeric_array(doc, json, 1, json.size() - 1, workers));
    CHJSON_CHECK(dump(doc.root()) == dump(expected.doc.root()));
    for (auto bad : {"[1,]", "[1,,2]", "[0.0,1 true]", "[1e+,2]", "[1, ,3]"}) {
      doc.clear();
      CHJSON_CHECK(!detail::parse_backed_numeric_array(doc, bad, 1, std::strlen(bad) - 1, workers));
      CHJSON_CHECK(doc.root().is_null());
    }
  }
  // A single long span can cross every nominal worker boundary.
  std::string large = "[1.0,2";
  large.append(32u * 1024u * 1024u, ' ');
  large += ",3.00,-4]";
  auto result = parse(large);
  CHJSON_CHECK(!result.err && dump(result.doc.root()) == "[1.0,2,3.00,-4]");
}

static void test_numeric_dump_boundaries() {
  std::string json = "[0";
  auto add = [&](std::int64_t n) { json += "," + std::to_string(n); };
  add((std::numeric_limits<std::int64_t>::min)());
  add((std::numeric_limits<std::int64_t>::max)());
  std::int64_t power = 1;
  for (unsigned width = 1; width <= 19; ++width) {
    for (int delta : {-1, 0, 1}) {
      add(power + delta);
      add(-power + delta);
    }
    if (width < 19) power *= 10;
  }
  std::uint64_t seed = 197;
  for (int i = 0; i < 512; ++i) {
    seed = seed * 6364136223846793005ull + 1;
    const auto magnitude = static_cast<std::int64_t>(seed >> 1);
    add(i % 2 ? -magnitude : magnitude);
  }
  for (unsigned len = 3; len <= 40; ++len) json += ",1." + std::string(len - 2, '0');
  json += "]";
  auto doc = parse(json);
  auto legacy = parse_value(json);
  CHJSON_CHECK(!doc.err && !legacy.err);
  std::string out = "prefix";
  dump_to(out, doc.doc.root());
  CHJSON_CHECK(out == "prefix" + json);
  for (const unsigned threads : {2u, 3u, 8u}) {
    out.assign("prefix");
    dump_to_mt(out, doc.doc.root(), {false, threads, 0, 1});
    CHJSON_CHECK(out == "prefix" + json);
  }
  CHJSON_CHECK(dump(legacy.val) == json);

  // Resume the general writer at the first raw token that cannot be buffered.
  json.pop_back();
  json += ",1." + std::string(509, '0') + ",1." + std::string(510, '0') + ",{\"x\":[false]},3.0]";
  legacy = parse_value(json);
  CHJSON_CHECK(!legacy.err);
  out = "prefix";
  dump_to(out, legacy.val);
  CHJSON_CHECK(out == "prefix" + json);
  out = "prefix";
  dump_to_mt(out, legacy.val, {false, 4, 0, 1});
  CHJSON_CHECK(out == "prefix" + json);

  // Programmatically constructed doubles have no raw token to copy.
  auto& array = legacy.val.as_array();
  array[0] = value::number(0.5);
  json.replace(1, 1, "0.5");
  CHJSON_CHECK(dump(legacy.val) == json);
  array[0] = value::integer(0);
  array[1] = value::number(0.25);
  json.replace(1, 3, "0");
  json.replace(3, json.find(',', 3) - 3, "0.25");
  CHJSON_CHECK(dump(legacy.val) == json);
  out = "prefix";
  dump_to_mt(out, legacy.val, {false, 3, 0, 1});
  CHJSON_CHECK(out == "prefix" + json);
}

static void test_long_integer_runs() {
  std::string prefix = "[12345678";
  for (int i = 0; i < 72; ++i)
    prefix += i % 2 ? ",-9223372036854775808" : ",9223372036854775807";
  for (const char* tail : {"]", ",0,-1,23456789]", ",1234567,12345678,123456789]",
                            ",1234567890123456,12345678901234567,123456789012345678]",
                            ",-9223372036854775809,9223372036854775808]",
                            ",18446744073709551616]", ",-0.000e+5,{\"n\":0}]"}) {
    const auto json = prefix + tail;
    check_modes(json, true);
    CHJSON_CHECK(dump(parse(json).doc.root()) == json);
  }
  for (const char* tail : {",01234567]", ",-]", ",12345678x]", ",1e+]", ","})
    check_modes(prefix + tail, false);
}

static void test_batched_array_output() {
  // Build the expected layout one element at a time. This also checks the
  // different floating-point spelling rules of the two pretty writers.
  auto check = [](const auto& root) {
    const auto& array = root.as_array();
    for (bool pretty : {false, true}) {
      std::string expected = "[";
      for (std::size_t i = 0; i < array.size(); ++i) {
        if (i) expected += ',';
        if (pretty) expected += "\n  ";
        dump_to(expected, array[i], pretty, pretty ? 2 : 0);
      }
      expected += pretty ? "\n]" : "]";
      CHJSON_CHECK(dump(root, pretty) == expected);
      for (bool reserve : {false, true}) {
        std::string out = "prefix";
        if (reserve) out.reserve(out.size() + expected.size());
        dump_to(out, root, pretty);
        CHJSON_CHECK(out == "prefix" + expected);
      }
      std::string parallel = "prefix";
      dump_to_mt(parallel, root, {pretty, 3, 0, 1});
      CHJSON_CHECK(parallel == "prefix" + expected);
    }
  };

  for (int count : {31, 32, 95, 96, 97, 288, 289, 1025}) {
    for (int kind = 0; kind < 5; ++kind) {
      std::string text = "[";
      for (int i = 0; i < count; ++i) {
        if (i) text += ',';
        if (kind == 0) text += i % 3 ? (i % 2 ? "true" : "false") : "null";
        if (kind == 1) text += i % 2 ? "-9223372036854775808" : "1.00e-9";
        if (kind == 2) text += '"' + std::string(i % 65, 'x') + '"';
        if (kind == 3) text += i % 2 ? R"("\u0000\n\t\\\"")" : R"("")";
        if (kind == 4) {
          // Alternate runs of integers and saved decimal tokens. Include
          // tokens just below, at and above the compact buffer limit.
          if (i >= 26 && i <= 29) text += "1." + std::string(508 + i - 26, '0');
          else text += i % 7 < 3 ? "1.2000e+01" : "-42";
        }
      }
      if (count == 97 || count == 289) text += R"(,{"tail":[-1,false]},"end")";
      text += ']';
      const auto dom = parse(text);
      const auto legacy = parse_value(text);
      CHJSON_CHECK(!dom.err && !legacy.err);
      check(dom.doc.root());
      check(legacy.val);
    }
  }
}

static void test_fixed_string_roots() {
  for (bool object : {false, true}) {
    for (unsigned width : {0u, 1u, 7u, 8u, 9u, 15u, 16u, 31u, 32u, 33u, 63u, 64u, 65u, 127u, 128u, 129u}) {
      std::string text = object ? "{" : "[";
      std::size_t payload = 0;
      constexpr unsigned count = 357;
      for (unsigned j = 0; j < count; ++j) {
        if (j) text += ',';
        if (object) {
          // Include duplicate keys and a short final key with no padding.
          const auto key = std::string(j % 32, 'k');
          text += '"' + key + "\":";
          payload += key.size();
        }
        text += '"' + std::string(width, static_cast<char>('a' + j % 26)) + '"';
        payload += width;
      }
      text += object ? '}' : ']';
      check_modes(text, true, {2, true});
      check_modes(text, false, {1, true});
      auto view = parse_view(text);
      auto owning = parse_owning_view(text);
      CHJSON_CHECK(!view.err && !owning.err);
      CHJSON_CHECK(dump(view.doc.root()) == text);
      if (width <= 128) {
        const auto bytes = count * (object ? sizeof(sv_member) : sizeof(sv_value));
        CHJSON_CHECK(view.doc.arena().bytes_used() == bytes);
        CHJSON_CHECK(owning.doc.arena().bytes_used() == bytes + payload);
      }
      const auto expected = text;
      text.assign(text.size(), '!');
      CHJSON_CHECK(dump(owning.doc.root()) == expected);
    }
  }

  std::string array = "[";
  for (int i = 0; i < 100; ++i) array += R"("xxxxxxxxxxxxxxxx",)";
  array += R"("xxxxxxxxxxxxxxxx"])";
  for (std::size_t offset : {2u, 21u, 500u, 1886u}) {
    for (char bad : {'\0', '\r', '\\', '"', static_cast<char>(0xff)}) {
      auto invalid = array;
      invalid[offset] = bad;
      check_modes(invalid, false);
    }
  }
  for (const char* token : {R"("abcdefghijklm\nt")", R"("abc\u0020def")", R"("short")", "null", "[true]"}) {
    auto mixed = array;
    mixed.replace(19 * 98 + 1, 18, token);
    check_modes(mixed, true);
  }

  // Long strings at both ends must not cause a run of short strings
  // in the middle to be sized like an array of 4 KiB elements.
  {
    const std::string large(4096, 'x');
    std::string input = "[\"" + large + "\",";
    for (int i = 0; i < 128; ++i) input += R"("a",)";
    input += '"' + large + "\"]";
    auto result = parse_view(input);
    CHJSON_CHECK(!result.err && dump(result.doc.root()) == input);
    CHJSON_CHECK(result.doc.arena().bytes_committed() <= 130 * sizeof(sv_value) + 1024);
  }

  // The owning parser copies large payloads across multiple arena blocks.
  // A non-divisor of the block size exercises the transition and final group.
  {
    std::string input = "[";
    constexpr std::size_t count = 12001;
    for (std::size_t j = 0; j < count; ++j) {
      if (j) input += ',';
      input += '"' + std::string(97, static_cast<char>('a' + j % 26)) + '"';
    }
    input += ']';
    const auto expected = input;
    auto result = parse_owning_view(input);
    input.clear();
    input.shrink_to_fit();
    CHJSON_CHECK(!result.err && dump(result.doc.root()) == expected);
    CHJSON_CHECK(result.doc.arena().bytes_used() == count * (sizeof(sv_value) + 97));
  }

  // Changing sizes must keep values and keys valid across arena reuse.
  document owned;
  for (unsigned length : {2u, 128u, 17u, 1u}) {
    std::string object = "{";
    for (int i = 0; i < 200; ++i) object += R"("key":")" + std::string(length, 'x') + "\",";
    object.back() = '}';
    CHJSON_CHECK(!parse_owning_view_into(owned, object));
    CHJSON_CHECK(dump(owned.root()) == object);
    object[object.size() - 4] = '\0';
    check_modes(object, false);
  }

  for (unsigned tail = 0; tail <= 64; ++tail) {
    std::string text(128 + tail, 'x');
    CHJSON_CHECK(detail::find_first_escape(text) == text.size());
    for (std::size_t i = 62; i < text.size(); ++i) {
      text[i] = '\n';
      CHJSON_CHECK(detail::find_first_escape(text) == i);
      text[i] = 'x';
    }
  }
}

static void test_plain_string_runs() {
  std::string prefix = "[";
  for (int i = 0; i < 300; ++i) {
    if (i) prefix += " ,\r\n ";
    prefix += '"' + std::string(i % 33, 's') + '"';
  }
  for (const char* suffix : {"]", R"(,"a\nb","\u4e2d",true])", R"(,{"v":[]},null])"}) {
    const auto text = prefix + suffix;
    check_modes(text, true);
    check_modes(text, false, {1, true});
  }
  // Large strings take the single-pass path. Check the boundary, plus a
  // short escaped element following the initial long run.
  for (unsigned width : {2047u, 2048u, 2049u}) {
    std::string large = "[";
    for (int i = 0; i < 150; ++i) large += '"' + std::string(width, 'x') + "\",";
    large += R"("a\nb",null])";
    check_modes(large, true);
  }
  const auto text = prefix + "] trailing";
  auto parsed = parse_value(text, {2, false});
  CHJSON_CHECK(!parsed.err && parsed.val.as_array().size() == 300);
  for (const char* suffix : {",", ",]", R"(,"bad\q"])", R"(,"missing)", R"( "no comma"])"}) {
    const auto invalid = prefix + suffix;
    const auto err = parse_value(invalid).err;
    const auto reference = parse_view(invalid).err;
    CHJSON_CHECK(err && err.code == reference.code && err.offset == reference.offset);
  }
}

static void test_parallel_dump_append() {
  for (const char* text : {"[]", "{}", "[1,{},true,[],3,4,5]",
                            R"({"a":[],"b":"\n","c":1,"b":{"s":false},"d":2})"}) {
    auto doc = parse(text);
    auto legacy = parse_value(text);
    CHJSON_CHECK(!doc.err && !legacy.err);
    for (bool pretty : {false, true}) {
      auto check = [&](const auto& root) {
        std::string expected = "prefix";
        dump_to(expected, root, pretty);
        std::string out;
        for (int pass = 0; pass < 2; ++pass) {
          out.assign("prefix");
          dump_to_mt(out, root, {pretty, 4, 0, 1});
          CHJSON_CHECK(out == expected);
        }
      };
      check(doc.doc.root());
      check(legacy.val);
    }
  }
}

static void test_escaped_storage() {
  std::string raw = "\"", decoded;
  for (int j = 0; j < 512; ++j) {
    raw += R"(\u0000\u0041\u03bb\uD83D\uDE03)";
    decoded.append("\0A\xCE\xBB\xF0\x9F\x98\x83", 8);
  }
  raw += '"';
  release_thread_caches();
  view_document view;
  document owned;
  for (int pass = 0; pass < 3; ++pass) {
    CHJSON_CHECK(!parse_view_into(view, raw));
    CHJSON_CHECK(!parse_owning_view_into(owned, raw));
    CHJSON_CHECK(view.root().as_string_view() == decoded);
    CHJSON_CHECK(owned.root().as_string_view() == decoded);
    CHJSON_CHECK(view.arena().bytes_used() == decoded.size());
    CHJSON_CHECK(owned.arena().bytes_used() == decoded.size());
  }
  // The next allocation can start immediately after the decoded bytes.
  check_modes("[" + raw + "," + raw + ",{\"k\":" + raw + "}]", true);
}

static void test_parallel_span_decoding() {
  std::string input = "[\n";
  const std::string body(4608, 'x');
  for (int j = 0; j < 256; ++j) {
    if (j) input += ",\n";
    input += R"("a\n)" + body + R"(\u0000\uD83D\uDE03\\\"")";
  }
  input += ']';
  const std::string original = input;
  release_thread_caches();
  // Seed the thread cache with several blocks too small for the root.
  {
    document warm;
    for (int i = 0; i < 4; ++i) warm.arena().reserve_bytes(warm.arena().bytes_committed() + 1);
  }
  auto result = parse(input);
  CHJSON_CHECK(!result.err && input == original);
  const auto usage = result.doc.memory_usage();
  CHJSON_CHECK(usage.parallel_capacity == 0 && usage.parallel_resource_bytes == 0);
  const bool parallel = detail::effective_threads(0) > 1 && input.size() >= CHJSON_PARSE_MT_MIN_BYTES &&
                        CHJSON_PARSE_MT_MIN_SPANS <= 256 && input.size() / 256 >= CHJSON_PARSE_MT_MIN_AVG_SPAN_BYTES;
  if (parallel) CHJSON_CHECK(result.doc.arena().blocks() == 1);
  {
    document moved = std::move(result.doc);
    const auto expected = "a\n" + body + std::string("\0\xF0\x9F\x98\x83\\\"", 7);
    CHJSON_CHECK(moved.root().as_array().size() == 256);
    for (const auto& item : moved.root().as_array()) CHJSON_CHECK(item.as_string_view() == expected);
    CHJSON_CHECK(!dump(moved.root()).empty());
  }
  if (parallel) {
    // The next serial parse must not inherit the parallel root allocation.
    const auto scalar = parse("0");
    CHJSON_CHECK(!scalar.err && scalar.doc.arena().blocks() == 0);
  }

  // Newlines introduced by earlier escapes do not change source positions.
  const auto bad = input.rfind("\\u0000") + 1;
  input[bad] = 'q';
  const auto failed = parse(input);
  CHJSON_CHECK(failed.err.code == error_code::invalid_escape && failed.err.offset == bad);
  CHJSON_CHECK(failed.err.line == 257 && failed.err.column == bad - input.rfind('\n'));

  // An escaped root key and its value occupy different ranges of a member.
  std::string object = "{";
  for (int j = 0; j < 256; ++j) {
    if (j) object += ',';
    object += "\"k\\t" + std::to_string(j) + "\":\"\\n" + body + "\"";
  }
  object += '}';
  auto parsed = parse(object);
  CHJSON_CHECK(!parsed.err);
  const auto* last = parsed.doc.root().find("k\t255");
  CHJSON_CHECK(last && last->as_string_view() == "\n" + body);

  // The span scan can finish before deciding to use the serial parser.
  const std::string huge(550000, 'v');
  const auto array = " \n[\"" + huge + "\",\"\\n" + huge + "\"]";
  release_thread_caches();
  auto few = parse(array + " extra", {2, false});
  CHJSON_CHECK(!few.err && few.doc.root().as_array().size() == 2);
  CHJSON_CHECK(few.doc.root().as_array()[1].as_string_view() == "\n" + huge);
  CHJSON_CHECK(parse(array, {1, true}).err.code == error_code::nesting_too_deep);
  CHJSON_CHECK(parse(array + " extra").err.code == error_code::trailing_characters);
  if (detail::effective_threads(0) > 1 && array.size() >= CHJSON_PARSE_MT_MIN_BYTES &&
      CHJSON_PARSE_MT_MIN_SPANS > 2 && array.size() / 2 >= CHJSON_PARSE_MT_MIN_AVG_SPAN_BYTES) {
    CHJSON_CHECK(few.doc.arena().bytes_used() == 2 * sizeof(sv_value));
  }
}

static void test_parallel_uneven_strings() {
  std::string json = "[";
  for (unsigned i = 0; i < 288; ++i) {
    if (i) json += ',';
    json += R"({"key\"":[[],{},{"body":")";
    json.append(i % 9 == 0 ? 24000 : 1800, 'v');
    if (i % 3 == 0) json += R"(\n\"\\)";
    json += R"(","id":)" + std::to_string(i) + "}]}";
  }
  json += ']';
  check_modes(json, true);
  auto owned = parse_owning_view(json);
  CHJSON_CHECK(!owned.err);
  const auto expected = dump(owned.doc.root());
  json.assign(json.size(), '!');
  CHJSON_CHECK(dump(owned.doc.root()) == expected);
}

void test_regressions() {
  test_primitive_arrays();
  test_numeric_dump_boundaries();
  test_long_integer_runs();
  test_batched_array_output();
  test_plain_string_runs();
  test_fixed_string_roots();
  test_parallel_dump_append();
  test_escaped_storage();
  test_parallel_span_decoding();
  test_parallel_uneven_strings();
  test_string_array_prefixes();
  test_numeric_array_prefixes();
  test_numeric_array_partitions();
  test_short_number_grammar();
  test_short_float_rounding();
  test_adjacent_readonly_escapes();
  test_wide_string_object_dump();
  test_dump_resume_and_escape_batches();
  test_utf8_and_boundaries();
  test_document_moves_and_reuse();
  test_memory_and_capacity();
  test_numeric_modes_and_locale();
  test_original_error_positions();
  test_error_after_long_line();
  test_parallel_and_deep_dump();
  test_bulk_strings_and_flat_arrays();
  test_escape_dump_spans();
  test_arena_trim_and_diagnostics();
  test_thread_cache_lifetimes();
}
