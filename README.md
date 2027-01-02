# uuid7pp

[![CI](https://github.com/toge/uuid7pp/actions/workflows/ci.yml/badge.svg)](https://github.com/toge/uuid7pp/actions/workflows/ci.yml)

高速に動作する C++23 以上の UUID v7 生成・変換ライブラリです。SIMD (x86 SSSE3 / AArch64 NEON / WASM SIMD、非対応環境ではスカラー) を活用し、ロックフリーかつスレッドセーフな設計により、128ビット UUID の生成と文字列変換を高速に行います。

## 特徴

- **超高速生成**: `xoshiro256++` PRNG とビット操作により、少ない命令数で UUID v7 を生成します。
- **SIMD 最適化**: 文字列変換(Hex変換)、パース、UUID比較にSIMD命令を使用しています。SIMD非対応環境ではスカラー実装へ自動フォールバックします。
- **ゼロアロケーション**: `to_chars` 関数を使用することで、ヒープメモリ割当なしで文字列化が可能。
- **UUID v7 準拠**: RFC 9562 に基づく48bitタイムスタンプ、バージョン7、および単調増加性をサポート。
- **時刻指定生成**: 過去や未来の特定の時刻を指定したUUIDv7の生成。
- **エコシステム統合**: `std::hash` および `std::format` (`std::formatter`) をサポート。
- **スレッドセーフ**: `thread_local` を利用した状態管理により、ロックフリーで動作。
- **モダン C++**: C++23 以上の機能（`if consteval`、`std::byteswap` など）を活用しています。
- **ポータブル SIMD**: x86 SSSE3、AArch64 NEON、WASM SIMD をネイティブ intrinsic で自前実装し、外部 SIMD ライブラリに依存しません。SIMD 非対応環境ではスカラー実装にフォールバックし、`UUID7PP_NO_SIMD` を定義すると明示的にスカラー実装を選択できます。

## パフォーマンス (ベンチマーク)

Catch2 を使用した、`boost::uuid` (v1.92.0) との比較結果です。
(環境: Linux (Fedora 45), GCC 16.2.1, x86_64 native (AMD Ryzen 7 7700))

| 操作                         | uuid7pp      | boost::uuid | 比較           |
| :--------------------------- | :----------- | :---------- | :------------- |
| **生成 (generate)**          | **~32.3 ns** | ~38.8 ns    | **1.20x 高速** |
| **文字列変換 (std::string)** | **~8.9 ns**  | ~8.9 ns     | **1.00x (同等)** |
| **文字列変換 (to_chars)**    | **~1.2 ns**  | N/A         | N/A            |

*注: `to_chars` はヒープ割当を行わないため、圧倒的なパフォーマンスを発揮します。*

## 使い方

### 基本的な生成と文字列変換

```cpp
#include "uuid7pp.hpp"
#include <iostream>
#include <format>

int main() {
    // 現在時刻で UUID v7 の生成
    auto const id = uuid7pp::generator::generate();

    // std::format による出力 (C++20/23)
    // {:x} 小文字・ハイフン (デフォルト)
    // {:X} 大文字・ハイフン
    // {:n} 小文字・ハイフンなし
    // {:N} 大文字・ハイフンなし
    std::cout << std::format("ID: {:X}\n", id);

    // 文字列からのパース (ハイフンの有無を問いません)
    auto const parsed = uuid7pp::from_chars("018E8C8A-EF80-7A00-BF9A-3F1F3A2C4D5E");
    if (parsed) {
        // ...
    }

    return 0;
}
```

### コンテナでの使用

`std::hash` に対応しているため、そのまま `unordered_set` 等で使用できます。

```cpp
std::unordered_set<uuid7pp::uuid> set;
set.insert(uuid7pp::generator::generate());
```

### パフォーマンス重視 (ゼロアロケーション)

```cpp
char buf[36];
auto const id = uuid7pp::generator::generate();
uuid7pp::to_chars(id, buf, true, false); // ハイフンあり、小文字
```

## 主な API

| API | 説明 |
| :--- | :--- |
| `uuid7pp::uuid` | 128ビット UUID 値。`==` / `<=>`、`std::hash`、`std::formatter` に対応 |
| `generator::generate()` / `generate_at(uint64_t)` | 現在時刻／指定ミリ秒で UUID v7 を生成（WASI では `generate_at(uint64_t)` のみ） |
| `generator::generate_at(time_point)` | `std::chrono::system_clock::time_point` 指定で生成（hosted のみ） |
| `generator::generate_batch(uuid*, std::size_t)` | 複数 UUID を一括生成（hosted のみ） |
| `generator::seed(uint64_t)` / `reset()` | PRNG のシード設定／TLS 状態のリセット |
| `to_chars(u, out, hyphen, upper)` / `to_chars_*` | バッファへ直接文字列化（ゼロアロケーション） |
| `to_string(u, hyphen, upper)` | `std::string` へ文字列化 |
| `from_chars(std::string_view)` | 36文字（ハイフンあり）/32文字（ハイフンなし）をパース。大文字小文字を区別しない |
| `extract_timestamp(u)` / `extract_timestamp_fast(u)` | タイムスタンプを `time_point` / `uint64_t` ミリ秒で抽出（fast は WASI でも利用可） |
| `get_version(u)` / `is_v7(u)` | バージョン取得／v7 判定 |
| `UUID7PP_VERSION` / `UUID7PP_VERSION_MAJOR` ほか | ヘッダのバージョン（`"0.1.0"` と各数値） |

## インストール

### 依存関係・対応環境
- C++23 以上のコンパイラ（外部ライブラリは不要です）
- CI 検証環境: Linux (GCC 14–16 / Clang 19–22)、Windows (MSVC)、macOS、WASI (`wasm32-wasip1` / `wasm32-wasip2`)
- SIMD: x86 SSSE3 / AArch64 NEON / WASM SIMD（非対応環境はスカラー実装。`UUID7PP_NO_SIMD` でスカラー固定可）

### 単一ヘッダとしての利用 (Wandbox / Compiler Explorer)

このライブラリは `uuid7pp.hpp` の1ファイルだけで完結しており、外部依存もありません。`uuid7pp.hpp` の全文をコピーして Wandbox や Compiler Explorer に貼り付けるか、`-I` で配置して `#include "uuid7pp.hpp"` で利用できます。追加の生成スクリプトや `single_include/` ディレクトリは不要です。

### CMake による組み込み
```cmake
find_package(uuid7pp REQUIRED)
target_link_libraries(your_target PRIVATE uuid7pp::uuid7pp)
```

## WASI 対応

`wasm32-wasip1` / `wasm32-wasip2` ターゲットでは、`__wasm__ && __wasi__` を満たす場合にヘッダ内で `UUID7PP_WASIP1`（wasm32-wasip1 / wasm32-wasip2 共通のマクロ名）を自動定義し、OS 依存 API を無効化します。手動で有効化するためのコンパイラフラグや CMake オプションはありません。WASI 向けビルドでも `-fno-exceptions` でビルドできます。

### WASI 環境での生成

`std::random_device` と `std::chrono::system_clock` は利用できないため、`generate()` / `generate_batch()` と `time_point` 版 API は無効化されます。`generate_at(uint64_t)` を使う場合は、`seed()` で環境の乱数源から明示的にシードすることを推奨します。

```cpp
uuid7pp::generator::seed(hardware_rng());  // 環境の乱数源でシードする
auto id = uuid7pp::generator::generate_at(unix_time_ms());
```

未シードのまま `generate_at` を呼ぶと固定シード `0` で初期化されます。複数プロセスで一意性が必要な場合は必ず `seed()` を呼んでください。

### 無効化される機能

| 機能                                                        | hosted               | WASI                          | 代替                                               |
| ----------------------------------------------------------- | -------------------- | ----------------------------- | -------------------------------------------------- |
| `generate()` / `generate_batch()`                           | `std::chrono::system_clock` で生成 | 無効                          | `seed()` + `generate_at(uint64_t)`                 |
| `generate_at(time_point)` / `extract_timestamp(time_point)` | `std::chrono` 変換   | 無効                          | `generate_at(uint64_t)` / `extract_timestamp_fast` |
| `to_string()` / `std::formatter` 特殊化                     | `std::string` を返す | 有効（WASI はヒープ利用可）   | 必要なら `to_chars()` でも可                       |

WASI 環境では例外送出は行わず、`-fno-exceptions` でビルドできます。

### vcpkg + cmake で wasm32-wasip1 をビルドする

```bash
cmake -B build -S . -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$HOME/vcpkg/scripts/buildsystems/vcpkg.cmake \
  -DVCPKG_TARGET_TRIPLET=wasm32-wasip1 \
  -DVCPKG_OVERLAY_TRIPLETS=$PWD/triplets \
  -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=/opt/wasi-sdk/share/cmake/wasi-sdk-p1.cmake
cmake --build build
file build/test/smoke_no_exceptions # WebAssembly
```

`--overlay-triplets` を使わず `$VCPKG_ROOT/triplets/community/wasm32-wasip1.cmake` に置いても同様です。wasm32-wasip2 の場合は `wasm32-wasip2` と `wasi-sdk-p2.cmake` に置き換えてください。

CI の `linux-wasip1` / `linux-wasip2` ジョブは `wasi-sdk` の各ターゲットで `smoke_no_exceptions` の wasm 生成と wasmtime 実行を検証し、hosted でも `-fno-exceptions` ビルドを検証しています。

## ライセンス

MIT License
