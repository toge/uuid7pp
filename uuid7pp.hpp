#ifndef UUID7PP_HPP__
#define UUID7PP_HPP__

// wasip1 環境では OS に依存する機能 (std::random_device / std::chrono::system_clock)
// を使用する次の API が無効化される:
//   generate() / generate_batch() / generate_at(time_point) / extract_timestamp(time_point)
// 例外送出は行わないため -fno-exceptions でもビルドできる。
#if defined(__wasm__) && defined(__wasi__)
#  define UUID7PP_WASIP1 1
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <compare>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <cstring>
#include <optional>
#include <version>

#if !defined(UUID7PP_WASIP1)
#include <atomic>
#include <chrono>
#include <random>
#endif

#ifdef __cpp_lib_format
#include <format>
#endif

#if defined(UUID7PP_WASIP1) && !defined(SIMDE_FLOAT16_API)
#define SIMDE_FLOAT16_API 1
#endif
#include <simde/x86/ssse3.h>
#include <simde/x86/sse4.1.h>

/**
 * @namespace uuid7pp
 * @brief 高速なUUID v7生成・変換ライブラリ
 *
 * SIMD (SSSE3/SSE4.1) を活用し、RFC 9562 準拠の UUID v7 を高速に生成・変換します。
 */
namespace uuid7pp {

/**
 * @struct xoshiro256
 * @brief xoshiro256++ 疑似乱数生成器
 */
struct xoshiro256 {
  uint64_t s[4];

  /**
   * @brief 次の64ビット乱数を生成する
   * @return 生成された64ビットの乱数値
   */
  auto next() noexcept -> uint64_t {
    auto const result{std::rotl(s[0] + s[3], 23) + s[0]};
    auto const t{s[1] << 17};
    s[2] ^= s[0];
    s[3] ^= s[1];
    s[1] ^= s[2];
    s[0] ^= s[3];
    s[2] ^= t;
    s[3] = std::rotl(s[3], 45);
    return result;
  }
};

/**
 * @struct uuid
 * @brief 128ビットのUUIDを表す構造体
 *
 * SIMD演算のために16バイト境界でアライメント済み
 */
struct alignas(16) [[nodiscard]] uuid {
  /** UUIDの生データ (16バイト) */
  std::array<uint8_t, 16> data;

  /**
   * @brief 等価比較演算子
   * @param other 比較対象のUUID
   * @return 一致する場合true (SIMDにより128ビットを一気に比較)
   */
  constexpr auto operator==(uuid const& other) const noexcept -> bool {
    if consteval {
      return data == other.data;
    } else {
      auto const v1{simde_mm_load_si128(reinterpret_cast<simde__m128i const*>(data.data()))};
      auto const v2{simde_mm_load_si128(reinterpret_cast<simde__m128i const*>(other.data.data()))};
      return simde_mm_movemask_epi8(simde_mm_cmpeq_epi8(v1, v2)) == 0xFFFF;
    }
  }

  /**
   * @brief 三方比較演算子 (C++20)
   * @param other 比較対象のUUID
   * @return 比較結果 (std::strong_ordering)
   * @note UUID v7 は最上位バイトから順にタイムスタンプ、バージョン、カウンタ、エントロピーが格納されているため、
   *       辞書順比較はそのまま時系列順の比較となります。
   */
  constexpr auto operator<=>(uuid const& other) const noexcept -> std::strong_ordering {
    return data <=> other.data;
  }
};

namespace detail {

/**
 * @struct state
 * @brief スレッドごとの生成器の状態
 */
struct state {
  xoshiro256 rng;    /**< 乱数生成器の状態 */
  uint64_t last_ms{0}; /**< 最後にUUIDを生成したミリ秒タイムスタンプ */
  uint16_t counter{0}; /**< 同一ミリ秒内での単調増加カウンタ */
  bool initialized{false}; /**< 初期化済みフラグ */
  bool has_last{false}; /**< 1回以上生成済みか */
};

/**
 * @brief splitmix64 の攪拌ステップ
 * @param z 攪拌対象の値
 * @return 攪拌後の値
 */
constexpr auto splitmix64_mix(uint64_t z) noexcept -> uint64_t {
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}

/**
 * @brief 複数のエントロピー源を攪拌して1つのシード値にまとめる
 */
constexpr auto mix_seed_sources(uint64_t const a, uint64_t const b, uint64_t const c,
                                uint64_t const d, uint64_t const e, uint64_t const f) noexcept -> uint64_t {
  auto h = splitmix64_mix(a ^ 0x9e3779b97f4a7c15ULL);
  h = splitmix64_mix(h ^ b);
  h = splitmix64_mix(h ^ c);
  h = splitmix64_mix(h ^ d);
  h = splitmix64_mix(h ^ e);
  h = splitmix64_mix(h ^ f);
  return h;
}

#if !defined(UUID7PP_WASIP1)
/**
 * @brief std::random_device 失敗時のフォールバックシードを生成する
 * @param st スレッドローカル状態 (アドレスをエントロピーに含める)
 * @return 攪拌済みのシード値
 */
inline auto fallback_seed(state const& st) noexcept -> uint64_t {
  static std::atomic<std::uintptr_t> seq{0};
  auto const steady{static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count())};
  auto const system{static_cast<uint64_t>(std::chrono::system_clock::now().time_since_epoch().count())};
  auto const counter{static_cast<uint64_t>(seq.fetch_add(1, std::memory_order_relaxed))};
  auto const state_addr{static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(&st))};
  auto const stack_addr{static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(&steady))};
  auto const seq_addr{static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(&seq))};
  return mix_seed_sources(steady, system, counter, state_addr, stack_addr, seq_addr);
}
#endif

/**
 * @brief SIMD用：16進数文字(ASCII)を数値(0-15)に変換する
 * @param v 16個のASCII文字を含む128ビットレジスタ
 * @param is_valid 各文字が16進数文字かどうかを表すマスクの出力先
 * @return 16個の数値(ニブル)を含むレジスタ。無効な文字に対応する値は不定。
 */
inline auto hex_to_nibble_simd(simde__m128i v, simde__m128i& is_valid) noexcept -> simde__m128i {
  auto const mask0f = simde_mm_set1_epi8(0x0F);
  auto const lo = simde_mm_and_si128(v, mask0f);
  auto const hi = simde_mm_and_si128(simde_mm_srli_epi16(v, 4), mask0f);

  // 各下位ニブルで許可される上位ニブル (3: '0'-'9', 4/6: 'A'-'F'/'a'-'f') のビットマスク
  auto const allowed_hi = simde_mm_shuffle_epi8(
    simde_mm_setr_epi8(0x08, 0x58, 0x58, 0x58, 0x58, 0x58, 0x58, 0x08,
                       0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00),
    lo);
  auto const hi_bit = simde_mm_shuffle_epi8(
    simde_mm_setr_epi8(0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x00,
                       0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00),
    hi);
  auto const zero = simde_mm_setzero_si128();
  is_valid = simde_mm_cmpgt_epi8(simde_mm_and_si128(allowed_hi, hi_bit), zero);

  auto const nibble_offset = simde_mm_shuffle_epi8(
    simde_mm_setr_epi8(0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x09, 0x00,
                       0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00),
    hi);
  return simde_mm_add_epi8(lo, nibble_offset);
}

/**
 * @brief 64bit値をビッグエンディアンに変換する (バイト列のエンディアンを吸収)
 */
inline auto to_big_endian(uint64_t const v) noexcept -> uint64_t {
  static_assert(std::endian::native == std::endian::little ||
                std::endian::native == std::endian::big,
                "Unsupported endianness");
  if constexpr (std::endian::native == std::endian::little) {
    return std::byteswap(v);
  } else {
    return v;
  }
}

template <bool Upper, bool Hyphen>
inline auto to_chars_impl(uuid const& u, char* out) noexcept -> void {
  auto const in{simde_mm_load_si128(reinterpret_cast<simde__m128i const*>(u.data.data()))};
  auto const mask{simde_mm_set1_epi8(0x0F)};

  simde__m128i const table = Upper
    ? simde_mm_setr_epi8('0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F')
    : simde_mm_setr_epi8('0','1','2','3','4','5','6','7','8','9','a','b','c','d','e','f');

  auto const low{simde_mm_and_si128(in, mask)};
  auto const high{simde_mm_and_si128(simde_mm_srli_epi16(in, 4), mask)};
  auto const hex_low{simde_mm_shuffle_epi8(table, low)};
  auto const hex_high{simde_mm_shuffle_epi8(table, high)};
  auto const res1{simde_mm_unpacklo_epi8(hex_high, hex_low)};
  auto const res2{simde_mm_unpackhi_epi8(hex_high, hex_low)};

  if constexpr (Hyphen) {
    alignas(16) char tmp[32];
    simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(tmp), res1);
    simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(tmp + 16), res2);
    std::memcpy(out, tmp, 8);
    out[8] = '-';
    std::memcpy(out + 9, tmp + 8, 4);
    out[13] = '-';
    std::memcpy(out + 14, tmp + 12, 4);
    out[18] = '-';
    std::memcpy(out + 19, tmp + 16, 4);
    out[23] = '-';
    std::memcpy(out + 24, tmp + 20, 12);
  } else {
    // 2 回の直接 storeu で tmp 経由の memcpy を避ける (YMM 経由より約 5.3ns 高速)
    simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(out), res1);
    simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(out + 16), res2);
  }
}
template <bool ExpectHyphen>
inline auto from_chars_impl(std::string_view s) noexcept -> std::optional<uuid> {
    alignas(16) char clean[32];
    char const* hex = s.data();
    if constexpr (ExpectHyphen) {
        if (s.length() != 36) return std::nullopt;
        if (s[8] != '-' || s[13] != '-' || s[18] != '-' || s[23] != '-') [[unlikely]] return std::nullopt;
        std::memcpy(clean,      s.data(),      8);
        std::memcpy(clean + 8,  s.data() + 9,  4);
        std::memcpy(clean + 12, s.data() + 14, 4);
        std::memcpy(clean + 16, s.data() + 19, 4);
        std::memcpy(clean + 20, s.data() + 24, 12);
        hex = clean;
    } else {
        if (s.length() != 32) return std::nullopt;
    }

    auto const v1{simde_mm_loadu_si128(reinterpret_cast<simde__m128i const*>(hex))};
    auto const v2{simde_mm_loadu_si128(reinterpret_cast<simde__m128i const*>(hex + 16))};
    simde__m128i valid1, valid2;
    auto const n1{hex_to_nibble_simd(v1, valid1)};
    auto const n2{hex_to_nibble_simd(v2, valid2)};
    if (simde_mm_movemask_epi8(simde_mm_and_si128(valid1, valid2)) != 0xFFFF) [[unlikely]] return std::nullopt;

    auto const mult{simde_mm_setr_epi8(16, 1, 16, 1, 16, 1, 16, 1,
                                       16, 1, 16, 1, 16, 1, 16, 1)};
    auto const p1{simde_mm_maddubs_epi16(n1, mult)};
    auto const p2{simde_mm_maddubs_epi16(n2, mult)};
    auto const packed{simde_mm_packus_epi16(p1, p2)};
    uuid res;
    simde_mm_store_si128(reinterpret_cast<simde__m128i*>(res.data.data()), packed);
    return res;
}
} // namespace detail

/**
 * @class generator
 * @brief UUID v7生成器
 *
 * スレッドごとに独立した状態を持ち、ロックフリーかつスレッドセーフに動作します。
 * RFC 9562 準拠の UUID v7 を極めて高速に生成します。
 */
class generator {
private:
  /** スレッドローカルな状態変数 */
  static inline thread_local detail::state tls_state;

  /**
   * @brief 64bit の種値を splitmix64 で 4 ワードの状態へ展開する
   * @param st 初期化対象の状態
   * @param seed_value 種値
   */
  static auto expand_seed(detail::state& st, uint64_t const seed_value) noexcept -> void {
    // splitmix64 で 4 ワードに展開する (8 回の rd 呼び出しより約 182us 高速)
    auto splitmix = [s = seed_value]() mutable -> uint64_t {
      s += 0x9e3779b97f4a7c15ULL;
      return detail::splitmix64_mix(s);
    };
    for (auto& val : st.rng.s) val = splitmix();
    st.initialized = true;
  }

  /**
   * @brief 乱数生成器の初期化
   * @param st 初期化対象の状態
   * @note wasip1 環境では std::random_device が利用できないため、
   *       固定シード (0) で初期化する。シード制御が必要な場合は seed() を呼ぶこと。
   *       ホスト環境で std::random_device が例外を送出した場合は、複数の時刻源・
   *       単調増加カウンタ・スレッド/アドレス固有値を splitmix64 で攪拌した
   *       フォールバックシードを生成し、noexcept を維持する。
   *       例外無効ビルドでは捕捉できないため、その場合は std::terminate となる。
   */
  static auto initialize(detail::state& st) noexcept -> void {
#if defined(UUID7PP_WASIP1)
    expand_seed(st, 0);
#else
    auto seed_value = uint64_t{0};
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
      auto rd{std::random_device{}};
      seed_value = (static_cast<uint64_t>(rd()) << 32) | rd();
    } catch (...) {
      seed_value = detail::fallback_seed(st);
    }
#else
    auto rd{std::random_device{}};
    seed_value = (static_cast<uint64_t>(rd()) << 32) | rd();
#endif
    expand_seed(st, seed_value);
#endif
  }

  /**
   * @brief ミリ秒、カウンタ、エントロピーからUUIDをパッキングする内部関数
   * @param ms 48ビットのミリ秒タイムスタンプ
   * @param counter 12ビットのカウンタ
   * @param entropy 62ビットの乱数エントロピー
   * @return 構築されたUUID
   */
  static inline auto pack(uint64_t const ms, uint16_t const counter, uint64_t const entropy) noexcept -> uuid {
    auto const high_final{((ms & 0xFFFF'FFFF'FFFFu) << 16) | (0x7000u | (counter & 0x0FFFu))};
    auto const low_final{(entropy & 0x3FFF'FFFF'FFFF'FFFFu) | 0x8000'0000'0000'0000u};
    // std::byteswap is a single bswap on little-endian x86, cheaper than simde shuffle.
    auto const hi_be{detail::to_big_endian(high_final)};
    auto const lo_be{detail::to_big_endian(low_final)};
    uuid res;
    std::memcpy(res.data.data(), &hi_be, sizeof(hi_be));
    std::memcpy(res.data.data() + 8, &lo_be, sizeof(lo_be));
    return res;
  }

  /**
   * @brief 次のUUID用のタイムスタンプとカウンタを進める
   * @param st 生成器の状態
   * @param ms 要求されたミリ秒タイムスタンプ
   */
  static inline auto next_index(detail::state& st, uint64_t const ms) noexcept -> void {
    constexpr uint64_t max_ts_ms{0xFFFF'FFFF'FFFFULL};
    auto const clamped_ms{ms > max_ts_ms ? max_ts_ms : ms};
    if (!st.has_last || clamped_ms > st.last_ms) [[likely]] {
      st.last_ms = clamped_ms;
      st.counter = 0;
      st.has_last = true;
    } else if (st.counter < 0x0FFF) [[likely]] {
      st.counter++;
    } else {
      st.last_ms = (st.last_ms + 1) & max_ts_ms;
      st.counter = 0;
    }
  }

public:
  /**
   * @brief TLS 状態をリセットする (テスト・デバッグ用)
   */
  static inline auto reset() noexcept -> void {
    tls_state = detail::state{};
  }

  /**
   * @brief 乱数生成器を明示的にシードする
   * @param seed_value 64bit の種値 (内部で splitmix64 により 4 ワードへ展開)
   * @note wasip1 環境では std::random_device を利用できないため、
   *       未シード状態では固定シード (0) で初期化される。
   *       シード制御が必要な場合はこの関数を呼ぶこと。ホスト環境でもテスト用に利用できる。
   */
  static inline auto seed(uint64_t const seed_value) noexcept -> void {
    expand_seed(tls_state, seed_value);
  }

#if !defined(UUID7PP_WASIP1)
  /**
   * @brief 現在時刻でUUID v7を生成する
   * @return 生成されたUUID
   */
  static inline auto generate() noexcept -> uuid {
    auto const now{std::chrono::system_clock::now()};
    auto const ms{static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count())};
    return generate_at(ms);
  }

  /**
   * @brief 指定した time_point でUUID v7を生成する
   * @param tp 生成時刻
   * @return 生成されたUUID
   */
  static inline auto generate_at(std::chrono::system_clock::time_point const tp) noexcept -> uuid {
    auto const raw_ms{
      std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch()).count()};
    return generate_at(raw_ms > 0 ? static_cast<uint64_t>(raw_ms) : uint64_t{0});
  }
#endif

  /**
   * @brief 指定したミリ秒タイムスタンプでUUID v7を生成する
   *
   * 同一時刻の呼び出しに対しては、スレッドローカルなカウンタをインクリメントして単調増加性を維持します。
   * カウンタが飽和した場合はタイムスタンプを 1ms 進めて生成を続けます (RFC 9562 Method 1)。
   * @param ms UNIXタイムスタンプ (ミリ秒)
   * @return 生成されたUUID
   * @note wasip1 環境では std::random_device を利用できないため、
   *       未シード状態では固定シード (0) で初期化される。
   */
  static inline auto generate_at(uint64_t const ms) noexcept -> uuid {
    auto& st{tls_state};
    if (!st.initialized) [[unlikely]] {
      initialize(st);
    }

    next_index(st, ms);
    return pack(st.last_ms, st.counter, st.rng.next());
  }

#if !defined(UUID7PP_WASIP1)
  static inline auto generate_batch(uuid* out, std::size_t n) noexcept -> std::size_t {
    if (n == 0 || out == nullptr) return 0;

    auto& st{tls_state};
    if (!st.initialized) [[unlikely]] initialize(st);

    auto const now{std::chrono::system_clock::now()};
    auto const ms{static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count())};

    // 単調増加を保つため、壁時計が過去に戻っても last_ms を巻き戻さない。
    next_index(st, ms);
    auto last_ms{st.last_ms};
    auto counter{st.counter};
    out[0] = pack(last_ms, counter, st.rng.next());
    for (std::size_t i = 1; i < n; ++i) {
      if (counter < 0x0FFF) [[likely]] {
        ++counter;
      } else {
        last_ms = (last_ms + 1) & 0xFFFF'FFFF'FFFFULL;
        counter = 0;
      }
      out[i] = pack(last_ms, counter, st.rng.next());
    }
    st.last_ms = last_ms;
    st.counter = counter;
    return n;
  }
#endif
};

/**
 * @brief UUIDをバッファに直接書き込む (メモリ割当なしの超高速版)
 *
 * 36文字(ハイフンあり)または32文字(ハイフンなし)を書き込み。ヌル終端は行わない。
 *
 * @param u 変換対象のUUID
 * @param out 書き込み先のバッファ (最低36バイトの空きが必要)
 * @param hyphen ハイフン ('-') を挿入するかどうか。デフォルトはtrue。
 * @param upper 16進数文字を大文字にするかどうか。デフォルトはfalse。
 */
inline auto to_chars(uuid const& u, char* out, bool const hyphen = true, bool const upper = false) noexcept -> void {
  if (upper) {
    if (hyphen) detail::to_chars_impl<true, true>(u, out);
    else        detail::to_chars_impl<true, false>(u, out);
  } else {
    if (hyphen) detail::to_chars_impl<false, true>(u, out);
    else        detail::to_chars_impl<false, false>(u, out);
  }
}

/**
 * @brief 大文字・ハイフン指定ありでUUIDをバッファに直接書き込む (unsafe API)
 * @param u 変換対象のUUID
 * @param out 書き込み先のバッファ (最低36バイトの空きが必要)
 * @param hyphen ハイフン ('-') を挿入するかどうか。デフォルトはtrue。
 */
inline auto to_chars_upper(uuid const& u, char* out, bool const hyphen = true) noexcept -> void {
    if (hyphen) detail::to_chars_impl<true, true>(u, out);
    else        detail::to_chars_impl<true, false>(u, out);
}

/**
 * @brief 小文字・ハイフン指定ありでUUIDをバッファに直接書き込む (unsafe API)
 * @param u 変換対象のUUID
 * @param out 書き込み先のバッファ (最低36バイトの空きが必要)
 * @param hyphen ハイフン ('-') を挿入するかどうか。デフォルトはtrue。
 */
inline auto to_chars_lower(uuid const& u, char* out, bool const hyphen = true) noexcept -> void {
    if (hyphen) detail::to_chars_impl<false, true>(u, out);
    else        detail::to_chars_impl<false, false>(u, out);
}

/**
 * @brief 小文字・ハイフンなしでUUIDをバッファに直接書き込む (unsafe API)
 * @param u 変換対象のUUID
 * @param out 書き込み先のバッファ (最低32バイトの空きが必要)
 */
inline auto to_chars_plain(uuid const& u, char* out) noexcept -> void {
    detail::to_chars_impl<false, false>(u, out);
}

/**
 * @brief 大文字・ハイフンなしでUUIDをバッファに直接書き込む (unsafe API)
 * @param u 変換対象のUUID
 * @param out 書き込み先のバッファ (最低32バイトの空きが必要)
 */
inline auto to_chars_plain_upper(uuid const& u, char* out) noexcept -> void {
    detail::to_chars_impl<true, false>(u, out);
}

/**
 * @brief 文字列からUUIDをパースする (SIMD高速化版)
 *
 * 36文字(ハイフンあり)および32文字(ハイフンなし)の両形式に対応。
 * 大文字・小文字を区別しない。
 *
 * @param s パース対象の文字列
 * @return パース成功時はUUID、失敗時(形式不正や無効な文字)はstd::nullopt
 */
[[nodiscard]]
inline auto from_chars(std::string_view s) noexcept -> std::optional<uuid> {
  if (s.length() == 36) return detail::from_chars_impl<true>(s);
  if (s.length() == 32) return detail::from_chars_impl<false>(s);
  return std::nullopt;
}

/**
 * @brief UUIDのバージョンを取得する
 * @param u 対象のUUID
 * @return バージョン番号 (0-15)
 * @note RFC 9562 Section 4.2: バージョンは `time_hi_and_version` フィールド (data[6]) の上位4ビットに格納される
 */
[[nodiscard]]
constexpr auto get_version(uuid const& u) noexcept -> uint8_t {
  return static_cast<uint8_t>(u.data[6] >> 4);
}

/**
 * @brief UUIDがバージョン7かつRFC 4122/9562バリアントであるかを確認する
 * @param u 対象のUUID
 * @return UUID v7であればtrue
 * @note RFC 9562 Section 4.1 & 4.2:
 *       - Version: 7 (0b0111)
 *       - Variant: 0b10 (RFC 4122) は `clock_seq_hi_and_reserved` (data[8]) の上位2ビットに格納される
 */
[[nodiscard]]
constexpr auto is_v7(uuid const& u) noexcept -> bool {
  return (get_version(u) == 7) && ((u.data[8] & 0xc0) == 0x80);
}

/**
 * @brief UUIDからミリ秒タイムスタンプを高速に抽出する (bare uint64_t)
 * @param u 抽出対象のUUID
 * @return ミリ秒単位のUnixタイムスタンプ (上位48bit)
 */
[[nodiscard]]
inline auto extract_timestamp_fast(uuid const& u) noexcept -> uint64_t {
    uint64_t v;
    std::memcpy(&v, u.data.data(), sizeof(v));
    return detail::to_big_endian(v) >> 16;
}

#if !defined(UUID7PP_WASIP1)
/**
 * @brief UUIDからミリ秒タイムスタンプを復元する
 * @param u 復元対象のUUID
 * @return 復元されたタイムスタンプ (std::chrono::system_clock::time_point)
 */
[[nodiscard]]
inline auto extract_timestamp(uuid const& u) noexcept -> std::chrono::system_clock::time_point {
  constexpr auto max_ms{static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::duration::max()).count())};
  auto const ms{extract_timestamp_fast(u)};
  if (ms >= max_ms) {
    return std::chrono::system_clock::time_point::max();
  }
  return std::chrono::system_clock::time_point{
    std::chrono::milliseconds{ms}};
}
#endif

/**
 * @brief 利便性のためのstd::string変換関数
 * @param u 変換対象のUUID
 * @param hyphen ハイフンを入れるかどうか。デフォルトはtrue
 * @param upper 大文字にするかどうか。デフォルトはfalse
 * @return 36文字または32文字のUUID文字列
 */
[[nodiscard]]
inline auto to_string(uuid const& u, bool const hyphen = true, bool const upper = false) -> std::string {
  std::string s(hyphen ? 36 : 32, '\0');
  to_chars(u, s.data(), hyphen, upper);
  return s;
}

} // namespace uuid7pp

/**
 * @brief std::hash の uuid7pp::uuid に対する特殊化
 *
 * 128ビットのデータを MurmurHash3 スタイルの手法でマージし、高速なハッシュ値を生成する。
 */
template <>
struct std::hash<uuid7pp::uuid> {
  /**
   * @brief ハッシュ値を計算する
   * @param u ハッシュ対象のUUID
   * @return 計算されたハッシュ値
   */
  auto operator()(uuid7pp::uuid const& u) const noexcept -> std::size_t {
    uint64_t h1, h2;
    std::memcpy(&h1, u.data.data(), sizeof(h1));
    std::memcpy(&h2, u.data.data() + 8, sizeof(h2));
    h1 ^= h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2);
    if constexpr (sizeof(std::size_t) < sizeof(uint64_t)) {
      h1 ^= (h1 >> 32);
    }
    return static_cast<std::size_t>(h1);
  }
};

#if defined(__cpp_lib_format)

/**
 * @brief std::formatter の uuid7pp::uuid に対する特殊化 (C++20/23対応)
 *
 * 使用可能な書式指定子:
 * - `{:x}` : 小文字、ハイフンあり (デフォルト)
 * - `{:X}` : 大文字、ハイフンあり
 * - `{:n}` : 小文字、ハイフンなし
 * - `{:N}` : 大文字、ハイフンなし
 *
 * 例: `std::print("{:X}", id);`
 */
template <>
struct std::formatter<uuid7pp::uuid> {
  /** 選択されたフォーマット形式 */
  char format_type = 'x';

  /**
   * @brief フォーマット文字列をパースする
   */
  constexpr auto parse(std::format_parse_context& ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && (*it == 'x' || *it == 'X' || *it == 'n' || *it == 'N')) {
      format_type = *it++;
    }
    if (it != ctx.end() && *it != '}') {
#if !defined(UUID7PP_WASIP1) && (defined(__cpp_exceptions) || defined(_CPPUNWIND))
      throw std::format_error("invalid UUID format specifier");
#else
      std::abort();
#endif
    }
    return it;
  }

  /**
   * @brief UUIDを指定された書式で出力する
   */
  template <typename FormatContext>
  auto format(uuid7pp::uuid const& u, FormatContext& ctx) const {
    char buf[36];
    bool const hyphen = (format_type == 'x' || format_type == 'X');
    bool const upper  = (format_type == 'X' || format_type == 'N');
    uuid7pp::to_chars(u, buf, hyphen, upper);
    return std::copy_n(buf, hyphen ? 36 : 32, ctx.out());
  }
};

#endif // __cpp_lib_format

#endif // UUID7PP_HPP__
