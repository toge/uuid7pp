#include <set>
#include <map>
#include <vector>
#include <algorithm>
#include <iterator>
#include <random>
#include <unordered_set>
#include <regex>
#include <format>

#include "catch2/catch_all.hpp"

#include "uuid7pp.hpp"

TEST_CASE("UUID v7 Generation", "[uuid]") {
  uuid7pp::generator::reset();
    SECTION("Basic generation") {
        auto const u1 = uuid7pp::generator::generate();
        auto const u2 = uuid7pp::generator::generate();
        CHECK(u1.data != u2.data);
    }

    SECTION("Monotonicity") {
        auto const u1 = uuid7pp::generator::generate();
        auto const u2 = uuid7pp::generator::generate();
        CHECK(u1.data < u2.data);
    }

    SECTION("Generate at specific time") {
        uint64_t const ts = 2000000000000ULL; // 2033-05-18
        auto const u = uuid7pp::generator::generate_at(ts);
        
        uint64_t extracted_ts = 0;
        for (int i = 0; i < 6; ++i) {
            extracted_ts = (extracted_ts << 8) | u.data[i];
        }
        CHECK(extracted_ts == ts);

        auto const u2 = uuid7pp::generator::generate_at(ts);
        CHECK(u.data < u2.data);
    }

    SECTION("Extract timestamp") {
        auto const now{std::chrono::system_clock::now()};
        auto const u{uuid7pp::generator::generate()};
        auto const extracted{uuid7pp::extract_timestamp(u)};
        
        // 1. generate() で生成した UUID から extract_timestamp() した結果が、
        //    生成時刻と 2ms 以内の誤差に収まること
        auto const diff{std::chrono::abs(std::chrono::duration_cast<std::chrono::milliseconds>(extracted - now))};
        CHECK(diff.count() <= 2);

        // 2. generate_at(tp) で特定時刻を指定した UUID から復元した時刻が tp と完全一致すること
        // (ミリ秒精度での比較)
        uuid7pp::generator::reset();  // last_ms をリセットして tp が確実に最新になるよう
        auto const tp{std::chrono::system_clock::time_point{std::chrono::milliseconds{1234567890123}}};
        auto const u_at{uuid7pp::generator::generate_at(tp)};
        CHECK(uuid7pp::extract_timestamp(u_at) == tp);

        // 3. from_chars でパースした既知の UUID 文字列からタイムスタンプが正しく復元されること
        // RFC 9562 example: 017f22e2-79b0-7cc3-98c4-dc0c0c07398f
        // unix_ts_ms: 0x017F22E279B0 (1645557742000)
        auto const s_known{"017f22e2-79b0-7cc3-98c4-dc0c0c07398f"};
        auto const u_known{uuid7pp::from_chars(s_known)};
        REQUIRE(u_known.has_value());
        auto const extracted_known{uuid7pp::extract_timestamp(*u_known)};
        auto const ms_known{std::chrono::duration_cast<std::chrono::milliseconds>(extracted_known.time_since_epoch()).count()};
        CHECK(ms_known == 1645557742000ULL);
    }

    SECTION("Version and Variant") {
        auto const u = uuid7pp::from_chars("017f22e2-79b0-7cc3-98c4-dc0c0c07398f").value();
        CHECK(uuid7pp::get_version(u) == 7);
        CHECK(uuid7pp::is_v7(u) == true);

        // v4 UUID: 550e8400-e29b-41d4-a716-446655440000
        auto const u4 = uuid7pp::from_chars("550e8400-e29b-41d4-a716-446655440000");
        REQUIRE(u4.has_value());
        CHECK(uuid7pp::get_version(*u4) == 4);
        CHECK(uuid7pp::is_v7(*u4) == false);

        // Nil UUID
        uuid7pp::uuid const nil_u{.data = {0}};
        CHECK(uuid7pp::get_version(nil_u) == 0);
        CHECK(uuid7pp::is_v7(nil_u) == false);

        // constexpr evaluation
        constexpr uuid7pp::uuid const c_u{.data = {0x01,0x02,0x03,0x04,0x05,0x06,0x71,0x08,0x89,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,0x10}};
        static_assert(uuid7pp::get_version(c_u) == 7);
        static_assert(uuid7pp::is_v7(c_u) == true);
        
        constexpr uuid7pp::uuid const c_nil{.data = {0}};
        static_assert(uuid7pp::get_version(c_nil) == 0);
        static_assert(uuid7pp::is_v7(c_nil) == false);
        static_assert(c_u == c_u);
        static_assert(c_u != c_nil);
        static_assert((c_u <=> c_nil) == std::strong_ordering::greater);
        static_assert((c_nil <=> c_u) == std::strong_ordering::less);
    }
}

TEST_CASE("UUID Conversion and Formatting", "[uuid]") {
  uuid7pp::generator::reset();
    auto const u = uuid7pp::generator::generate();

    SECTION("Default to_string") {
        auto const s = uuid7pp::to_string(u);
        CHECK(s.length() == 36);
        CHECK(s[8] == '-');
    }

    SECTION("No hyphen") {
        auto const s = uuid7pp::to_string(u, false);
        CHECK(s.length() == 32);
        CHECK(s.find('-') == std::string::npos);
        
        auto const p = uuid7pp::from_chars(s);
        REQUIRE(p.has_value());
        CHECK(*p == u);
    }

    SECTION("Uppercase") {
        auto const s = uuid7pp::to_string(u, true, true);
        std::regex const re("^[0-9A-F]{8}-[0-9A-F]{4}-7[0-9A-F]{3}-[89AB][0-9A-F]{3}-[0-9A-F]{12}$");
        CHECK(std::regex_match(s, re));
        
        auto const p = uuid7pp::from_chars(s);
        REQUIRE(p.has_value());
        CHECK(*p == u);
    }

    SECTION("std::format integration") {
        CHECK(std::format("{}", u) == uuid7pp::to_string(u));
        CHECK(std::format("{:x}", u) == uuid7pp::to_string(u));
        CHECK(std::format("{:X}", u) == uuid7pp::to_string(u, true, true));
        CHECK(std::format("{:n}", u) == uuid7pp::to_string(u, false, false));
        CHECK(std::format("{:N}", u) == uuid7pp::to_string(u, false, true));
        std::string out;
        std::format_to(std::back_inserter(out), "{:X}", u);
        CHECK(out == uuid7pp::to_string(u, true, true));
    }

    SECTION("Invalid UUID format specifiers") {
        // Check parse directly: vformat itself can reject unconsumed characters.
        for (std::string_view spec : {"z}", "xx}", "N0"}) {
            CAPTURE(spec);
            std::format_parse_context ctx{spec};
            CHECK_THROWS_AS(std::formatter<uuid7pp::uuid>{}.parse(ctx), std::format_error);
        }
        CHECK_THROWS_AS(std::vformat("{:xx}", std::make_format_args(u)), std::format_error);
    }
}

TEST_CASE("UUID Container Integration", "[uuid]") {
  uuid7pp::generator::reset();
    SECTION("std::unordered_set") {
        std::unordered_set<uuid7pp::uuid> set;
        auto const u1 = uuid7pp::generator::generate();
        auto const u2 = uuid7pp::generator::generate();
        
        set.insert(u1);
        set.insert(u2);
        
        CHECK(set.size() == 2);
        CHECK(set.contains(u1));
    }
}

TEST_CASE("UUID Comparison and Ordering", "[uuid]") {
  uuid7pp::generator::reset();
    SECTION("Three-way comparison and strong ordering") {
        auto const u1 = uuid7pp::from_chars("0185966b-4e6a-7000-8000-000000000000").value();
        auto const u2 = uuid7pp::from_chars("0185966b-4e6a-7000-8000-000000000001").value();
        auto const u1_again = u1;

        CHECK((u1 <=> u2) == std::strong_ordering::less);
        CHECK((u2 <=> u1) == std::strong_ordering::greater);
        CHECK((u1 <=> u1_again) == std::strong_ordering::equal);
        
        // Relational operators derived from <=>
        CHECK(u1 < u2);
        CHECK(u1 <= u2);
        CHECK(u2 > u1);
        CHECK(u2 >= u1);
        CHECK(!(u1 > u2));
        CHECK(u1 <= u1_again);
        CHECK(u1 >= u1_again);
    }

    SECTION("Time-sequential sorting") {
        std::vector<uuid7pp::uuid> uuids;
        // Generate UUIDs with explicit increasing timestamps
        uuids.push_back(uuid7pp::generator::generate_at(1000));
        uuids.push_back(uuid7pp::generator::generate_at(2000));
        uuids.push_back(uuid7pp::generator::generate_at(3000));

        auto original = uuids;
        std::shuffle(uuids.begin(), uuids.end(), std::mt19937{std::random_device{}()});
        std::sort(uuids.begin(), uuids.end());

        CHECK(uuids == original);
    }

    SECTION("std::map as key") {
        std::map<uuid7pp::uuid, int> m;
        auto const u1 = uuid7pp::generator::generate_at(1000);
        auto const u2 = uuid7pp::generator::generate_at(2000);
        
        m[u1] = 1;
        m[u2] = 2;
        
        CHECK(m.size() == 2);
        CHECK(m[u1] == 1);
        CHECK(m[u2] == 2);
    }

    SECTION("Binary search with std::lower_bound") {
        std::vector<uuid7pp::uuid> uuids;
        for (uint64_t ts = 1000; ts <= 5000; ts += 1000) {
            uuids.push_back(uuid7pp::generator::generate_at(ts));
        }

        // Search for UUID at or after 2500ms
        auto const target_ts = 2500ULL;
        // Create a search key (Nil UUID with specific timestamp)
        uuid7pp::uuid search_key{.data = {}};
        for (int i = 0; i < 6; ++i) {
            search_key.data[i] = static_cast<uint8_t>((target_ts >> (8 * (5 - i))) & 0xFF);
        }

        auto it = std::lower_bound(uuids.begin(), uuids.end(), search_key);
        REQUIRE(it != uuids.end());
        CHECK(uuid7pp::extract_timestamp(*it) == std::chrono::system_clock::time_point{std::chrono::milliseconds{3000}});
    }
}

TEST_CASE("NTTP to_chars_impl<Upper,Hyphen> matches existing to_chars", "[nttp][refactor]") {
  uuid7pp::generator::reset();
    auto const u = uuid7pp::from_chars("017f22e2-79b0-7cc3-98c4-dc0c0c07398f").value();

    char buf_existing[36];
    char buf_impl[36];

    SECTION("Upper=false, Hyphen=true") {
        uuid7pp::to_chars(u, buf_existing, true, false);
        uuid7pp::detail::to_chars_impl<false, true>(u, buf_impl);
        CHECK(std::string_view(buf_existing, 36) == std::string_view(buf_impl, 36));
    }
    SECTION("Upper=true, Hyphen=true") {
        uuid7pp::to_chars(u, buf_existing, true, true);
        uuid7pp::detail::to_chars_impl<true, true>(u, buf_impl);
        CHECK(std::string_view(buf_existing, 36) == std::string_view(buf_impl, 36));
    }
    SECTION("Upper=false, Hyphen=false (32 bytes)") {
        uuid7pp::to_chars(u, buf_existing, false, false);
        uuid7pp::detail::to_chars_impl<false, false>(u, buf_impl);
        CHECK(std::string_view(buf_existing, 32) == std::string_view(buf_impl, 32));
    }
    SECTION("Upper=true, Hyphen=false (32 bytes)") {
        uuid7pp::to_chars(u, buf_existing, false, true);
        uuid7pp::detail::to_chars_impl<true, false>(u, buf_impl);
        CHECK(std::string_view(buf_existing, 32) == std::string_view(buf_impl, 32));
    }
}

TEST_CASE("NTTP from_chars_impl<ExpectHyphen> matches existing from_chars", "[nttp][refactor]") {
  uuid7pp::generator::reset();
    auto const u = uuid7pp::generator::generate();
    auto const s_hyphen = uuid7pp::to_string(u, true, false);
    auto const s_plain  = uuid7pp::to_string(u, false, false);

    SECTION("ExpectHyphen=true") {
        auto const a = uuid7pp::from_chars(s_hyphen);
        auto const b = uuid7pp::detail::from_chars_impl<true>(s_hyphen);
        REQUIRE(a.has_value());
        REQUIRE(b.has_value());
        CHECK(*a == *b);
    }
    SECTION("ExpectHyphen=false") {
        auto const a = uuid7pp::from_chars(s_plain);
        auto const b = uuid7pp::detail::from_chars_impl<false>(s_plain);
        REQUIRE(a.has_value());
        REQUIRE(b.has_value());
        CHECK(*a == *b);
    }
    SECTION("ExpectHyphen=true with plain input returns nullopt") {
        auto const b = uuid7pp::detail::from_chars_impl<true>(s_plain);
        CHECK_FALSE(b.has_value());
    }
    SECTION("ExpectHyphen=false with hyphen input returns nullopt (length mismatch)") {
        auto const b = uuid7pp::detail::from_chars_impl<false>(s_hyphen);
        CHECK_FALSE(b.has_value());
    }
}

TEST_CASE("generator::generate_batch basic", "[perf][batch]") {
  uuid7pp::generator::reset();
    constexpr std::size_t N = 100;
    alignas(16) uuid7pp::uuid buf[N];
    auto const count = uuid7pp::generator::generate_batch(buf, N);
    CHECK(count == N);

    std::unordered_set<uuid7pp::uuid> set;
    for (std::size_t i = 0; i < N; ++i) set.insert(buf[i]);
    CHECK(set.size() == N);
}

TEST_CASE("generator::generate_batch edge cases", "[perf][batch]") {
  uuid7pp::generator::reset();
    alignas(16) uuid7pp::uuid buf[1];
    CHECK(uuid7pp::generator::generate_batch(buf, 0) == 0);
    CHECK(uuid7pp::generator::generate_batch(buf, 1) == 1);
    CHECK(buf[0].data[6] >> 4 == 7);  // v7
}

TEST_CASE("generator::generate counter saturation advances timestamp", "[perf][saturation]") {
  uuid7pp::generator::reset();
    // 十分に大きな ms で TLS を確実に前進させ、counter を 0 から開始
    constexpr uint64_t ms = 0xFFFF'FFFF'FFF0ULL;
    uuid7pp::uuid last;
    for (int i = 0; i < 0x1000 + 8; ++i) {
        last = uuid7pp::generator::generate_at(ms);
    }
    // counter が 0x0FFF で飽和したら last_ms が +1 進むため、
    // 最後の UUID のタイムスタンプは ms より大きくなる
    auto const ts = uuid7pp::extract_timestamp_fast(last);
    CHECK(ts > ms);
}

TEST_CASE("generator::generate_at clamps out-of-range timestamps", "[uuid][time]") {
    auto const counter_of = [](uuid7pp::uuid const& u) -> uint16_t {
        return static_cast<uint16_t>(((u.data[6] & 0x0F) << 8) | u.data[7]);
    };

    uuid7pp::generator::reset();
    auto const u_zero = uuid7pp::generator::generate_at(uint64_t{0});
    CHECK(uuid7pp::extract_timestamp_fast(u_zero) == 0);
    CHECK(counter_of(u_zero) == 0);
    auto const u_zero2 = uuid7pp::generator::generate_at(uint64_t{0});
    CHECK(counter_of(u_zero2) == 1);

    uuid7pp::generator::reset();
    auto const neg_tp = std::chrono::system_clock::time_point{std::chrono::milliseconds{-1000}};
    auto const u_neg = uuid7pp::generator::generate_at(neg_tp);
    CHECK(uuid7pp::extract_timestamp_fast(u_neg) == 0);
    CHECK(counter_of(u_neg) == 0);

    uuid7pp::generator::reset();
    constexpr uint64_t max_ts = 0xFFFF'FFFF'FFFFULL;
    auto const u_max = uuid7pp::generator::generate_at(max_ts + 100);
    CHECK(uuid7pp::extract_timestamp_fast(u_max) == max_ts);
    CHECK(counter_of(u_max) == 0);

    uuid7pp::uuid last;
    for (int i = 0; i < 0x1000; ++i) {
        last = uuid7pp::generator::generate_at(max_ts + 100);
    }
    CHECK(uuid7pp::extract_timestamp_fast(last) == max_ts);
    CHECK(counter_of(last) == 0x0FFF);
}

TEST_CASE("extract_timestamp handles 2262年以降のタイムスタンプ", "[perf][timestamp]") {
    uuid7pp::generator::reset();
    constexpr uint64_t max_ts = 0xFFFF'FFFF'FFFFULL;
    constexpr auto max_ms = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::duration::max()).count());
    auto const u = uuid7pp::generator::generate_at(max_ts);
    if (max_ts > max_ms) {
        CHECK(uuid7pp::extract_timestamp(u) == std::chrono::system_clock::time_point::max());
    } else {
        CHECK(uuid7pp::extract_timestamp(u) ==
              std::chrono::system_clock::time_point{std::chrono::milliseconds{max_ts}});
    }
}

TEST_CASE("generator::generate_batch saturation returns full count", "[perf][saturation]") {
  uuid7pp::generator::reset();
    // 同一 ms 内で 0x1000 を超える個数を 1 回の batch で要求 → 飽和しても常に n 個生成
    alignas(16) static uuid7pp::uuid buf[0x1000 + 8];
    auto const k = uuid7pp::generator::generate_batch(buf, 0x1000 + 8);
    CHECK(k == 0x1000 + 8);  // 常に要求数を生成
    for (std::size_t i = 0; i < k; ++i) {
        CHECK(buf[i].data[6] >> 4 == 7);
    }
    // 生成されたものは単調増加 (飽和時に ms が進むため保証される)
    for (std::size_t i = 1; i < k; ++i) {
        CHECK(buf[i - 1].data < buf[i].data);
    }
}

TEST_CASE("generator::generate_batch preserves monotonicity after future generate_at", "[perf][batch]") {
  uuid7pp::generator::reset();
    // わずか未来を指定して last_ms を進める (飽和しない 1 回のみ)
    auto const now{std::chrono::system_clock::now()};
    auto const future_ms{static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count()) + 1000};
    auto const u_future = uuid7pp::generator::generate_at(future_ms);

    // batch は壁時計が過去でも last_ms を巻き戻さず、直前の UUID より大きい値を生成する
    alignas(16) uuid7pp::uuid buf[4];
    auto const k = uuid7pp::generator::generate_batch(buf, 4);
    CHECK(k == 4);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(u_future.data < buf[i].data);
        if (i > 0) CHECK(buf[i - 1].data < buf[i].data);
        auto const bts = uuid7pp::extract_timestamp_fast(buf[i]);
        CHECK(bts >= future_ms);
    }
}

TEST_CASE("generator::generate_batch uses counter 0x0FFF and continues without skipping", "[perf][batch][saturation]") {
  uuid7pp::generator::reset();
    alignas(16) static uuid7pp::uuid buf[0x1000 + 1];
    auto const k = uuid7pp::generator::generate_batch(buf, 0x1000 + 1);
    REQUIRE(k == 0x1000 + 1);

    auto const counter = [](uuid7pp::uuid const& u) -> uint16_t {
        return static_cast<uint16_t>(((u.data[6] & 0x0F) << 8) | u.data[7]);
    };
    CHECK(counter(buf[0]) == 0);
    CHECK(counter(buf[0x0FFF]) == 0x0FFF);
    CHECK(uuid7pp::extract_timestamp_fast(buf[0x0FFF]) == uuid7pp::extract_timestamp_fast(buf[0]));
    CHECK(counter(buf[0x1000]) == 0);
    CHECK(uuid7pp::extract_timestamp_fast(buf[0x1000]) == uuid7pp::extract_timestamp_fast(buf[0]) + 1);

    // batch 直後の generate_at は最後に使ったカウンタの次から継続する (スキップしない)
    auto const u_next = uuid7pp::generator::generate_at(uuid7pp::extract_timestamp_fast(buf[0x1000]));
    CHECK(counter(u_next) == 1);
    CHECK(uuid7pp::extract_timestamp_fast(u_next) == uuid7pp::extract_timestamp_fast(buf[0x1000]));
}

TEST_CASE("from_chars rejects non-hex characters", "[uuid][parse]") {
    auto const expect_invalid = [](std::string_view s) {
        CHECK_FALSE(uuid7pp::from_chars(s).has_value());
    };

    expect_invalid("------------------------------------");
    expect_invalid("@@@@@@@@-@@@@-@@@@-@@@@-@@@@@@@@@@@@");
    expect_invalid("018e8c8a-ef80-7a00-bf9a-3f1f3a2c4d5g");
    expect_invalid("018e8c8a-ef80-7a00-bf9a-3f1f3a2c4d5-");
    expect_invalid("018e8c8a-ef80-7a00-bf9a-3f1f3a2c4d/e");
    expect_invalid("018e8c8a-ef80-7a00-bf9a-3f1f3a2c4d5:");
    expect_invalid("018e8c8a-ef80-7a00-bf9a-3f1f3a2c4d5 ");
    expect_invalid("018e8c8a-ef80-7a00-bf9a-3f1f3a2c4d5\x80");
    expect_invalid("018e8c8aef807a00bf9a3f1f3a2c4d5-");
    expect_invalid("018e8c8aef807a00bf9a3f1f3a2c4d5@");

    auto const valid_hyphen = uuid7pp::from_chars("018E8C8A-EF80-7A00-BF9A-3F1F3A2C4D5E");
    REQUIRE(valid_hyphen.has_value());
    REQUIRE(valid_hyphen->data[0] == 0x01);
    REQUIRE(valid_hyphen->data[15] == 0x5E);

    auto const valid_plain = uuid7pp::from_chars("018e8c8aef807a00bf9a3f1f3a2c4d5e");
    REQUIRE(valid_plain.has_value());
    CHECK(*valid_plain == *valid_hyphen);

    for (int c = 0; c < 256; ++c) {
        std::string s(32, '0');
        s[0] = static_cast<char>(c);
        auto const expected = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        auto const parsed = uuid7pp::from_chars(s);
        CHECK(parsed.has_value() == expected);
        if (parsed) {
            auto const nibble = c <= '9' ? c - '0' : ((c | 0x20) - 'a' + 10);
            CHECK(parsed->data[0] == static_cast<uint8_t>(nibble << 4));
        }
    }
}

TEST_CASE("generator::generate_batch monotonicity", "[perf][batch]") {
  uuid7pp::generator::reset();
    constexpr std::size_t N = 100;
    alignas(16) uuid7pp::uuid buf[N];
    uuid7pp::generator::generate_batch(buf, N);
    for (std::size_t i = 1; i < N; ++i) {
        CHECK(buf[i - 1].data < buf[i].data);
    }
}

TEST_CASE("extract_timestamp_fast matches extract_timestamp", "[perf][timestamp]") {
  uuid7pp::generator::reset();
    auto const u = uuid7pp::from_chars("017f22e2-79b0-7cc3-98c4-dc0c0c07398f").value();
    auto const fast = uuid7pp::extract_timestamp_fast(u);
    auto const tp = uuid7pp::extract_timestamp(u);
    auto const ms_existing = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch()).count());
    CHECK(fast == ms_existing);

    // 既知 UUID (RFC 9562 example)
    auto const known = uuid7pp::from_chars("017f22e2-79b0-7cc3-98c4-dc0c0c07398f");
    REQUIRE(known.has_value());
    CHECK(uuid7pp::extract_timestamp_fast(*known) == 1645557742000ULL);
}

TEST_CASE("detail::fallback_seed mixes all entropy sources", "[seed]") {
    constexpr auto constexpr_base = uuid7pp::detail::mix_seed_sources(1, 2, 3, 4, 5, 6);
    static_assert(constexpr_base == uuid7pp::detail::mix_seed_sources(1, 2, 3, 4, 5, 6));
    static_assert(constexpr_base != uuid7pp::detail::mix_seed_sources(0, 2, 3, 4, 5, 6));

    auto const base = constexpr_base;
    CHECK(base == uuid7pp::detail::mix_seed_sources(1, 2, 3, 4, 5, 6));
    CHECK(base != uuid7pp::detail::mix_seed_sources(0, 2, 3, 4, 5, 6));
    CHECK(base != uuid7pp::detail::mix_seed_sources(1, 0, 3, 4, 5, 6));
    CHECK(base != uuid7pp::detail::mix_seed_sources(1, 2, 0, 4, 5, 6));
    CHECK(base != uuid7pp::detail::mix_seed_sources(1, 2, 3, 0, 5, 6));
    CHECK(base != uuid7pp::detail::mix_seed_sources(1, 2, 3, 4, 0, 6));
    CHECK(base != uuid7pp::detail::mix_seed_sources(1, 2, 3, 4, 5, 0));

    uuid7pp::detail::state st{};
    CHECK(uuid7pp::detail::fallback_seed(st) != 0);
}

TEST_CASE("unsafe to_chars_upper / to_chars_plain variants", "[perf][unsafe]") {
  uuid7pp::generator::reset();
    auto const u = uuid7pp::from_chars("017f22e2-79b0-7cc3-98c4-dc0c0c07398f").value();

    char buf_a[36], buf_b[36];
    uuid7pp::to_chars(u, buf_a, true, true);
    uuid7pp::to_chars_upper(u, buf_b, true);
    CHECK(std::string_view(buf_a, 36) == std::string_view(buf_b, 36));

    char buf_c[32], buf_d[32];
    uuid7pp::to_chars(u, buf_c, false, false);
    uuid7pp::to_chars_plain(u, buf_d);
    CHECK(std::string_view(buf_c, 32) == std::string_view(buf_d, 32));

    char buf_e[32], buf_f[32];
    uuid7pp::to_chars(u, buf_e, false, true);
    uuid7pp::to_chars_plain_upper(u, buf_f);
    CHECK(std::string_view(buf_e, 32) == std::string_view(buf_f, 32));

    char buf_g[36], buf_h[36];
    uuid7pp::to_chars(u, buf_g, true, false);
    uuid7pp::to_chars_lower(u, buf_h, true);
    CHECK(std::string_view(buf_g, 36) == std::string_view(buf_h, 36));
}
