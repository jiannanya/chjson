#include <chjson/chjson.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <iostream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace {

using clock_type = std::chrono::steady_clock;

template <class T>
inline void do_not_optimize(const T& v) {
  // Portable optimization barrier: a compiler fence plus a read through volatile.
  // Deliberately avoids inline assembly so the benchmark builds unchanged on any
  // compiler/target combination.
  std::atomic_signal_fence(std::memory_order_seq_cst);
  static volatile unsigned char sink = 0;
  const unsigned char* p = reinterpret_cast<const unsigned char*>(&v);
  sink = p[0];
}

std::string make_payload(std::size_t n_objects, std::size_t str_len) {
  std::mt19937_64 rng(1234567);
  std::uniform_int_distribution<int> ch('a', 'z');

  std::string s;
  s.reserve(n_objects * (str_len + 64));
  s.push_back('[');
  for (std::size_t i = 0; i < n_objects; ++i) {
    if (i) s.push_back(',');
    s += "{\"id\":";
    s += std::to_string(static_cast<std::uint64_t>(i));
    s += ",\"ok\":";
    s += (i % 2 == 0) ? "true" : "false";
    s += ",\"name\":\"";

    for (std::size_t k = 0; k < str_len; ++k) {
      // Keep it ASCII (no escaping) to make pure parse cost visible.
      s.push_back(static_cast<char>(ch(rng)));
    }

    // Add some escapes/unicode occasionally.
    if ((i % 16) == 0) {
      s += "\\n";
      s += "\\u4F60\\u597D";
    }

    s += "\",\"val\":";
    // Keep this field float-heavy to stress number parsing.
    s += (i % 3 == 0) ? "3.141592653589793" : "1e-10";
    s += "}";
  }
  s.push_back(']');
  return s;
}

std::string make_workload(std::string_view mode, std::size_t count, std::size_t str_len) {
  if (mode == "objects") return make_payload(count, str_len);
  if (mode == "late_nested_array") {
    auto out = make_payload(count, str_len);
    out.pop_back();
    if (count) out += ',';
    out += "[1,{\"nested\":true}]]";
    return out;
  }
  if (mode == "late_nested_object" || mode == "string_object") {
    std::string out = "{";
    for (std::size_t i = 0; i < count; ++i) {
      if (i) out += ',';
      out += '"' + std::to_string(i) + "\":\"" + std::string(str_len, 'x') + '"';
    }
    if (mode == "string_object") return out + '}';
    if (count) out += ',';
    out += "\"nested\":[1,{\"ok\":true}]}";
    return out;
  }
  if (mode == "scalar") return "123";
  // Explicit scalar inputs also exercise signs, parser cutoffs and lazy floats.
  if (mode.substr(0, 7) == "scalar:") return std::string(mode.substr(7));
  std::string out = "[";
  for (std::size_t i = 0; i < count; ++i) {
    if (i) out += ',';
    if (mode == "integers") out += std::to_string(i);
    else if (mode == "booleans") out += i % 2 ? "true" : "false";
    else if (mode == "nulls") out += "null";
    else if (mode == "variable_strings") {
      out += '"' + std::string((i * 17u) % (str_len ? str_len : 1), 'x') + '"';
    }
    else if (mode == "last_escape") {
      out += '"' + std::string(str_len, 'x');
      if (i + 2 == count) out += "\\n";
      out += '"';
    }
    else if (mode == "uneven_strings") {
      out += '"';
      for (unsigned j = 0; j < (i % 16 ? 1u : 8u); ++j) out.append(str_len, 'x');
      out += '"';
    }
    else if (mode == "long_integers") out += i % 2 ? "-9223372036854775808" : "123456789012345678";
    else if (mode == "floats") out += (i % 2) ? "3.141592653589793" : "1.23456789e-10";
    else if (mode == "strings") out += '"' + std::string(str_len, 'x') + '"';
    else if (mode == "escaped_strings") out += "\"\\n" + std::string(str_len, 'x') + "\\u4F60\\u597D\"";
    else if (mode == "dense_escapes") {
      out += '"';
      for (std::size_t j = 0; j < str_len; ++j) out += "\\n\\\"\\\\";
      out += '"';
    }
    else if (mode == "utf8_strings") {
      out += '"';
      for (std::size_t j = 0; j < str_len / 6; ++j) out += "\xE4\xBD\xA0\xE5\xA5\xBD";
      out += std::string(str_len % 6, 'x') + '"';
    }
    else if (mode == "bmp_strings" || mode == "unicode_escapes") {
      const std::string_view unit = mode == "bmp_strings"
          ? "\xED\x95\x9C\xE0\xA0\x80" : R"(\u5b89\uD83D\uDE03\u0061)";
      out += '"';
      for (std::size_t j = 0; j < str_len; ++j) out += unit;
      out += '"';
    }
    else if (mode == "mixed_utf8") {
      out += '"';
      const std::string_view samples[] = {"\xC3\xA9\xCE\xA9", "\xCE\xBB\xE4\xB8\xAD\xF0\x9F\x98\x80\x61", "\xF0\x9F\x98\x80\xF0\x9F\x8C\x8D", "\xED\x95\x9C\xEA\xB8\x80\xE4\xB8\xAD"};
      const auto unit = samples[i % 4];
      for (std::size_t j = 0; j < str_len / unit.size(); ++j) out += unit;
      out += '"';
    }
    else if (mode == "mixed_numbers") {
      constexpr std::string_view tokens[] = {"0", "-17", "12345678", "98765432109", "-9223372036854775808",
          "18446744073709551616", "1e23", "1e-99", "1.234567890123456789e98", "-0.000000000000000001"};
      out += tokens[i % (sizeof(tokens) / sizeof(tokens[0]))];
    }
    else if (mode == "mixed_records") {
      out += "\n  { \"id\" : " + std::to_string(i);
      out += R"(, "escaped\u0020key" : [null, false, -0.0, 1.20e-9], )";
      out += R"("longer property name" : {"text" : ")";
      out += std::string((str_len ? i % str_len : 0), 'x');
      out += R"(\n\u0041)" "\xE4\xB8\xAD\xF0\x9F\x8C\x8D" R"(", "empty" : {}} })";
    }
    else if (mode == "empty") out += "{\"a\":[],\"b\":{}}";
    else throw std::invalid_argument("unknown workload; use objects, late_nested_array, late_nested_object, integers, long_integers, floats, booleans, nulls, strings, string_object, variable_strings, last_escape, uneven_strings, escaped_strings, dense_escapes, utf8_strings, bmp_strings, unicode_escapes, mixed_utf8, mixed_records, mixed_numbers, empty, scalar, or scalar:<JSON>");
  }
  out += ']';
  return out;
}

struct bench_result {
  double seconds{0.0};
  std::size_t bytes{0};
};

struct memory_counts {
  bool available{false};
  std::size_t input{0}, parallel{0}, resources{0};
};
template<class Doc>
auto collect_memory(const Doc& doc, int) -> decltype(doc.memory_usage(), memory_counts{}) {
  const auto m = doc.memory_usage();
  return {true, m.input_capacity, m.parallel_capacity, m.parallel_resource_bytes};
}
template<class Doc>
memory_counts collect_memory(const Doc&, ...) { return {}; }

template <class Fn>
bench_result run_median(std::size_t runs, Fn&& fn) {
  if (runs <= 1) return fn();
  std::vector<double> secs;
  secs.reserve(runs);
  std::size_t bytes = 0;
  for (std::size_t r = 0; r < runs; ++r) {
    const auto br = fn();
    secs.push_back(br.seconds);
    bytes = br.bytes;
  }
  std::nth_element(secs.begin(), secs.begin() + (secs.size() / 2), secs.end());
  return {secs[secs.size() / 2], bytes};
}

bench_result bench_parse_dom(std::string_view json, std::size_t iters) {
  const auto t0 = clock_type::now();
  for (std::size_t i = 0; i < iters; ++i) {
    auto r = chjson::parse(json);
    if (r.err) throw std::runtime_error("benchmark input did not parse");
    do_not_optimize(r.err.code);
    do_not_optimize(r.doc.root().type());
  }
  const auto t1 = clock_type::now();
  const double sec = std::chrono::duration<double>(t1 - t0).count();
  return {sec, json.size() * iters};
}

bench_result bench_parse_insitu(std::string_view json, std::size_t iters, std::size_t& used_bytes_out, std::size_t& committed_bytes_out,
                               std::size_t& blocks_out) {
  used_bytes_out = 0;
  committed_bytes_out = 0;
  blocks_out = 0;

  chjson::document doc;
  doc.reserve_buffer(json.size());

  const auto t0 = clock_type::now();
  for (std::size_t i = 0; i < iters; ++i) {
    auto err = chjson::parse_in_situ_into(doc, json);
    if (err) throw std::runtime_error("benchmark input did not parse");
    do_not_optimize(err.code);
    do_not_optimize(doc.root().type());
  }
  const auto t1 = clock_type::now();
  // Read stats after timing to avoid affecting the measured parse throughput.
  used_bytes_out = doc.arena().bytes_used();
  committed_bytes_out = doc.arena().bytes_committed();
  blocks_out = doc.arena().blocks();
  const double sec = std::chrono::duration<double>(t1 - t0).count();
  return {sec, json.size() * iters};
}

bench_result bench_dump_dom(std::string_view json, std::size_t iters) {
  auto r = chjson::parse(json);
  if (r.err) {
    std::cerr << "input parse failed\n";
    std::exit(1);
  }

  const auto t0 = clock_type::now();
  std::size_t bytes = 0;
  for (std::size_t i = 0; i < iters; ++i) {
    auto out = chjson::dump(r.doc.root());
    bytes += out.size();
    do_not_optimize(out.size());
  }
  const auto t1 = clock_type::now();
  const double sec = std::chrono::duration<double>(t1 - t0).count();
  return {sec, bytes};
}

template<bool Owning>
bench_result bench_parse_readonly(std::string_view json, std::size_t iters, std::size_t* capacity = nullptr) {
  std::conditional_t<Owning, chjson::document, chjson::view_document> doc;
  const auto t0 = clock_type::now();
  for (std::size_t i = 0; i < iters; ++i) {
    chjson::error err;
    if constexpr (Owning) err = chjson::parse_owning_view_into(doc, json);
    else err = chjson::parse_view_into(doc, json);
    if (err) throw std::runtime_error("benchmark input did not parse");
    do_not_optimize(doc.root().type());
  }
  const auto elapsed = clock_type::now() - t0;
  if (capacity) *capacity = doc.arena().bytes_committed();
  return {std::chrono::duration<double>(elapsed).count(), json.size() * iters};
}

bench_result bench_dump_reuse(std::string_view json, std::size_t iters) {
  auto r = chjson::parse(json);
  if (r.err) throw std::runtime_error("benchmark input did not parse");
  std::string out;
  out.reserve(json.size());
  std::size_t bytes = 0;
  const auto t0 = clock_type::now();
  for (std::size_t i = 0; i < iters; ++i) {
    out.clear();
    chjson::dump_to(out, r.doc.root());
    bytes += out.size();
    do_not_optimize(out.size());
    do_not_optimize(out.data());
  }
  const auto t1 = clock_type::now();
  return {std::chrono::duration<double>(t1 - t0).count(), bytes};
}

void print_mbps(const char* name, const bench_result& r) {
  const double mb = static_cast<double>(r.bytes) / (1024.0 * 1024.0);
  const double mbps = (r.seconds > 0.0) ? (mb / r.seconds) : 0.0;
  std::cout << name << ": " << mbps << " MiB/s (" << r.seconds << " s)" << "\n";
}

} // namespace

int main(int argc, char** argv) {
  std::size_t n_objects = 2000;
  std::size_t str_len = 24;
  std::size_t iters = 200;
  std::size_t runs = 5;

  if (argc >= 2) n_objects = static_cast<std::size_t>(std::stoull(argv[1]));
  if (argc >= 3) iters = static_cast<std::size_t>(std::stoull(argv[2]));
  if (argc >= 4) runs = static_cast<std::size_t>(std::stoull(argv[3]));
  const std::string_view mode = argc >= 5 ? argv[4] : "objects";
  if (argc >= 6) str_len = static_cast<std::size_t>(std::stoull(argv[5]));
  if (iters == 0 || runs == 0) {
    std::cerr << "iterations and runs must be positive\n";
    return 2;
  }

  if (mode == "batch") {
    const std::string input = "{\"id\":11,\"name\":\"" + std::string(str_len, 's') + "\"}";
    std::vector<std::string_view> inputs(n_objects, input);
    std::vector<chjson::document_parse_result> results(n_objects);
    auto measure = [&] {
      const auto start = clock_type::now();
      for (std::size_t i = 0; i < iters; ++i)
        chjson::parse_many_into(results.data(), inputs.data(), inputs.size());
      const auto elapsed = clock_type::now() - start;
      for (const auto& result : results)
        if (result.err || !result.doc.root().find("name")) throw std::runtime_error("invalid batch result");
      return bench_result{std::chrono::duration<double>(elapsed).count(), input.size() * n_objects * iters};
    };
    const auto result = run_median(runs, measure);
    print_mbps("parse(batch)", result);
    std::cout << result.seconds * 1e9 / iters << " ns/batch\n";
    return 0;
  }
  if (mode == "late_error") {
    std::string input(n_objects, ' ');
    if (str_len)
      for (std::size_t i = str_len; i <= input.size(); i += str_len) input[i - 1] = '\n';
    input += '?';
    chjson::view_document doc;
    print_mbps("parse(late_error)", run_median(runs, [&] {
      const auto start = clock_type::now();
      for (std::size_t i = 0; i < iters; ++i) {
        const auto err = chjson::parse_view_into(doc, input);
        if (err.code != chjson::error_code::invalid_value || err.offset != n_objects)
          throw std::runtime_error("incorrect error location");
        do_not_optimize(err.column);
      }
      return bench_result{std::chrono::duration<double>(clock_type::now() - start).count(), input.size() * iters};
    }));
    return 0;
  }
  if (mode == "large_floats") {
    const auto input = make_workload("floats", n_objects, 0);
    {
      const auto parsed = chjson::parse(input);
      if (parsed.err || parsed.doc.root().as_array().size() != n_objects) {
        std::cerr << "unexpected number of parsed elements\n";
        return 1;
      }
    }
    print_mbps("parse(large_floats)", run_median(runs, [&] { return bench_parse_dom(input, iters); }));
    return 0;
  }

  const std::string payload = make_workload(mode, n_objects, str_len);
  std::cout << "workload: " << mode << "\n";
  std::cout << "payload bytes: " << payload.size() << "\n";

  // A fresh thread has no inherited parse caches. Measure cold document storage
  // separately from the reused arena below; neither is process RSS.
  std::size_t cold_used = 0, cold_committed = 0, cold_dump_capacity = 0;
  memory_counts memory;
  std::thread measure([&] {
    auto parsed = chjson::parse(payload);
    if (parsed.err) std::abort();
    cold_used = parsed.doc.arena().bytes_used();
    cold_committed = parsed.doc.arena().bytes_committed();
    memory = collect_memory(parsed.doc, 0);
    cold_dump_capacity = chjson::dump(parsed.doc.root()).capacity();
  });
  measure.join();
  std::cout << "cold arena used bytes: " << cold_used << ", committed bytes: " << cold_committed << '\n';
  std::cout << "cold dump capacity bytes: " << cold_dump_capacity << '\n';
  if (memory.available)
    std::cout << "cold input capacity: " << memory.input << ", parallel capacity: " << memory.parallel
              << ", parallel resource bytes: " << memory.resources << '\n';

  // Warm-up
  {
    auto r = chjson::parse(payload);
    do_not_optimize(r.doc.root().type());
  }
  {
    auto r = chjson::parse_in_situ(std::string(payload));
    do_not_optimize(r.doc.root().type());
  }

  print_mbps("parse(dom)", run_median(runs, [&] { return bench_parse_dom(payload, iters); }));

  std::size_t used_sum = 0;
  std::size_t committed_sum = 0;
  std::size_t blocks_sum = 0;
  auto insitu_parse = run_median(runs, [&] { return bench_parse_insitu(payload, iters, used_sum, committed_sum, blocks_sum); });
  print_mbps("parse(in_situ)", insitu_parse);
  std::cout << "arena used bytes: " << used_sum
            << ", committed bytes: " << committed_sum
            << ", blocks: " << blocks_sum << "\n";

  print_mbps("dump(dom)", run_median(runs, [&] { return bench_dump_dom(payload, iters); }));
  print_mbps("dump(reuse)", run_median(runs, [&] { return bench_dump_reuse(payload, iters); }));
  std::size_t view_capacity = 0, owning_capacity = 0;
  print_mbps("parse(view_reuse)", run_median(runs, [&] {
    return bench_parse_readonly<false>(payload, iters, &view_capacity);
  }));
  print_mbps("parse(owning_view_reuse)", run_median(runs, [&] {
    return bench_parse_readonly<true>(payload, iters, &owning_capacity);
  }));
  std::cout << "view arena capacity bytes: " << view_capacity
            << ", owning view arena capacity bytes: " << owning_capacity << '\n';

  const bool mixed = mode == "mixed_records" || mode == "mixed_utf8";
  if (mixed || (argc >= 7 && std::string_view(argv[6]) == "--value")) {
    print_mbps("parse(value)", run_median(runs, [&] {
      const auto start = clock_type::now();
      for (std::size_t i = 0; i < iters; ++i) {
        const auto parsed = chjson::parse_value(payload);
        if (parsed.err) throw std::runtime_error("benchmark input did not parse");
        do_not_optimize(parsed.val.type());
      }
      return bench_result{std::chrono::duration<double>(clock_type::now() - start).count(), payload.size() * iters};
    }));
    const auto parsed = chjson::parse_value(payload);
    if (parsed.val.is_array())
      std::cout << "value array capacity bytes: " << parsed.val.as_array().capacity() * sizeof(chjson::value) << '\n';
    if (parsed.val.is_object())
      std::cout << "value object capacity bytes: " << parsed.val.as_object().capacity() * sizeof(chjson::value::object::value_type) << '\n';
    const auto doc = chjson::parse(payload);
    auto measure_dump = [&](const auto& root, bool pretty) {
      std::string out;
      chjson::dump_to(out, root, pretty);
      const auto start = clock_type::now();
      for (std::size_t i = 0; i < iters; ++i) {
        out.clear();
        chjson::dump_to(out, root, pretty);
        do_not_optimize(out.size());
      }
      return bench_result{std::chrono::duration<double>(clock_type::now() - start).count(), out.size() * iters};
    };
    print_mbps("dump(value_reuse)", run_median(runs, [&] { return measure_dump(parsed.val, false); }));
    print_mbps("dump(value_pretty)", run_median(runs, [&] { return measure_dump(parsed.val, true); }));
    print_mbps("dump(dom_pretty)", run_median(runs, [&] { return measure_dump(doc.doc.root(), true); }));
  }

  return 0;
}
