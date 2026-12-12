#include <unity.h>
#include <string.h>
#include "../../src/parse.h"

using namespace cw;

void setUp() {}
void tearDown() {}

static void test_wei() {
    double e = 0;
    TEST_ASSERT_TRUE(parse_hex_wei_to_eth("0x1bc16d674ec80000", e));
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 2.0, e);
    // 25 ETH > 2^64 wei
    TEST_ASSERT_TRUE(parse_hex_wei_to_eth("0x15af1d78b58c400000", e));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 400.0, e);
    TEST_ASSERT_TRUE(parse_hex_wei_to_eth("0x0", e));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, e);
    TEST_ASSERT_FALSE(parse_hex_wei_to_eth("123", e));
    TEST_ASSERT_FALSE(parse_hex_wei_to_eth("0xzz", e));
}

static void test_eth_rpc() {
    double e = 0;
    TEST_ASSERT_TRUE(parse_eth_rpc_balance(R"({"jsonrpc":"2.0","id":1,"result":"0x75f610f70ed200000"})", e));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 136.0, e);
    TEST_ASSERT_FALSE(parse_eth_rpc_balance(R"({"jsonrpc":"2.0","id":1,"error":{"code":-32602}})", e));
}

static void test_eth_batch() {
    // Real-shaped reply (out of order, one revert/error, one empty "0x").
    const char *js = R"([{"jsonrpc":"2.0","id":3,"result":"0x0000000000000000000000000000000000000000000000000de0b6b3a7640000"},
      {"jsonrpc":"2.0","id":1,"result":"0x1bc16d674ec80000"},
      {"jsonrpc":"2.0","id":2,"error":{"code":-32000,"message":"execution reverted"}},
      {"jsonrpc":"2.0","id":4,"result":"0x"},
      {"jsonrpc":"2.0","id":9,"result":"0x1"}])";
    double v[4]; bool ok[4];
    TEST_ASSERT_TRUE(cw::parse_eth_batch(js, v, ok, 4));
    TEST_ASSERT_TRUE(ok[0]); TEST_ASSERT_DOUBLE_WITHIN(1e-12, 2.0, v[0]);
    TEST_ASSERT_FALSE(ok[1]);
    TEST_ASSERT_TRUE(ok[2]); TEST_ASSERT_DOUBLE_WITHIN(1e-12, 1.0, v[2]);
    TEST_ASSERT_TRUE(ok[3]); TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.0, v[3]);
    TEST_ASSERT_FALSE(cw::parse_eth_batch(R"({"result":"0x1"})", v, ok, 4));
    // Two-word return (Everstake withdrawRequest): only the first word counts.
    const char *two = R"([{"jsonrpc":"2.0","id":1,"result":"0x00000000000000000000000000000000000000000000000029a2241af62c00000000000000000000000000000000000000000000000000000de0b6b3a7640000"}])";
    TEST_ASSERT_TRUE(cw::parse_eth_batch(two, v, ok, 1));
    TEST_ASSERT_TRUE(ok[0]); TEST_ASSERT_DOUBLE_WITHIN(1e-12, 3.0, v[0]);
}

static void test_esplora() {
    double b = 0;
    const char *j = R"({"address":"bc1q","chain_stats":{"funded_txo_count":3,"funded_txo_sum":150000000,"spent_txo_count":1,"spent_txo_sum":65000000,"tx_count":4},"mempool_stats":{"funded_txo_count":0,"funded_txo_sum":1000,"spent_txo_count":0,"spent_txo_sum":0,"tx_count":0}})";
    TEST_ASSERT_TRUE(parse_esplora_balance(j, b));
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 0.85001, b);
    TEST_ASSERT_FALSE(parse_esplora_balance("Invalid Bitcoin address", b));
}

static void test_solana() {
    double s = 0;
    TEST_ASSERT_TRUE(parse_solana_balance(R"({"jsonrpc":"2.0","result":{"context":{"slot":1},"value":120500000000},"id":1})", s));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 120.5, s);
    TEST_ASSERT_FALSE(parse_solana_balance(R"({"jsonrpc":"2.0","error":{"code":-32602,"message":"Invalid param"},"id":1})", s));
}

static void test_klines() {
    const char *j = R"([[1700000000000,"46000.1","46500","45900","46018.56","12.3",1700007199999,"1","2","3","4","0"],)"
                    R"([1700007200000,"46018.56","47000","46000","46694.17","10",1700014399999,"1","2","3","4","0"]])";
    float c[4];
    TEST_ASSERT_EQUAL(2, parse_kline_closes(j, c, 4));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 46018.56f, c[0]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 46694.17f, c[1]);
    TEST_ASSERT_EQUAL(1, parse_kline_closes(j, c, 1));
    TEST_ASSERT_EQUAL(0, parse_kline_closes("[]", c, 4));
}

static void test_tickers() {
    const char *j = R"([{"symbol":"BTCUSDT","priceChangePercent":"-1.162","lastPrice":"46694.17","highPrice":"47554","lowPrice":"45649"},)"
                    R"({"symbol":"SOLUSDT","priceChangePercent":"-3.678","lastPrice":"56.56","highPrice":"60","lowPrice":"55"}])";
    Ticker t[ASSET_COUNT];
    TEST_ASSERT_TRUE(parse_tickers(j, t));
    TEST_ASSERT_TRUE(t[BTC].ok);
    TEST_ASSERT_FALSE(t[ETH].ok);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 56.56, t[SOL].price);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, -1.162, t[BTC].change_pct);
}

static void test_addresses() {
    TEST_ASSERT_TRUE(is_valid_btc_address("bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh"));
    TEST_ASSERT_TRUE(is_valid_btc_address("1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa"));
    TEST_ASSERT_TRUE(is_valid_btc_address("3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy"));
    TEST_ASSERT_FALSE(is_valid_btc_address("bc1qXY2"));
    TEST_ASSERT_FALSE(is_valid_btc_address("0x0000000000000000000000000000000000000000"));
    TEST_ASSERT_TRUE(is_valid_eth_address("0xde0B295669a9FD93d5F28D9Ec85E40f4cb697BAe"));
    TEST_ASSERT_FALSE(is_valid_eth_address("0xde0B295669a9FD93d5F28D9Ec85E40f4cb697BA"));
    TEST_ASSERT_TRUE(is_valid_sol_address("9WzDXwBbmkg8ZTbNMqUxvQRAyrZzDsGYdLVL9zYtAWWM"));
    TEST_ASSERT_FALSE(is_valid_sol_address("0OIl0OIl0OIl0OIl0OIl0OIl0OIl0OIl0OIl"));
}

static void test_format() {
    char b[40];
    fmt_usd(58745.123, 2, b, sizeof b); TEST_ASSERT_EQUAL_STRING("$58,745.12", b);
    fmt_usd(39690.04, 0, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("$39,690", b);
    fmt_usd(999.999, 2, b, sizeof b);   TEST_ASSERT_EQUAL_STRING("$1,000.00", b);
    fmt_usd(0.5, 2, b, sizeof b);       TEST_ASSERT_EQUAL_STRING("$0.50", b);
    fmt_usd(1234567.0, 0, b, sizeof b); TEST_ASSERT_EQUAL_STRING("$1,234,567", b);
    fmt_money(54210.05, 2, "EUR ", b, sizeof b); TEST_ASSERT_EQUAL_STRING("EUR 54,210.05", b);
    fmt_money(85171550.0, 0, "ARS ", b, sizeof b); TEST_ASSERT_EQUAL_STRING("ARS 85.2M", b);
    fmt_money(103.33e6, 0, "ARS ", b, sizeof b); TEST_ASSERT_EQUAL_STRING("ARS 103M", b);
    fmt_money(2.5e9, 2, "COP ", b, sizeof b); TEST_ASSERT_EQUAL_STRING("COP 2.50B", b);
    fmt_money(-12.5, 2, "R$", b, sizeof b); TEST_ASSERT_EQUAL_STRING("-R$12.50", b);
    fmt_amount(0.85, b, sizeof b);      TEST_ASSERT_EQUAL_STRING("0.85", b);
    fmt_amount(120, b, sizeof b);       TEST_ASSERT_EQUAL_STRING("120", b);
    fmt_amount(0.00012345, b, sizeof b);TEST_ASSERT_EQUAL_STRING("0.00012345", b);
    fmt_amount(1234.5, b, sizeof b);    TEST_ASSERT_EQUAL_STRING("1,234.5", b);
    fmt_pct(-1.454, b, sizeof b);       TEST_ASSERT_EQUAL_STRING("-1.45%", b);
    fmt_pct(2, b, sizeof b);            TEST_ASSERT_EQUAL_STRING("+2.00%", b);
    shorten_address("bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh", b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("bc1qxy...0wlh", b);
}

static void test_fiat() {
    Fiat f;
    TEST_ASSERT_TRUE(fiat_from_code("ARS", f)); TEST_ASSERT_EQUAL(ARS, f);
    TEST_ASSERT_FALSE(fiat_from_code("JPY", f));
    bool inv;
    TEST_ASSERT_NULL(fiat_fx_symbol(USD, inv));
    TEST_ASSERT_EQUAL_STRING("EURUSDT", fiat_fx_symbol(EUR, inv)); TEST_ASSERT_TRUE(inv);
    TEST_ASSERT_EQUAL_STRING("USDTARS", fiat_fx_symbol(ARS, inv)); TEST_ASSERT_FALSE(inv);
    double p = 0;
    TEST_ASSERT_TRUE(parse_binance_price(R"({"symbol":"USDTARS","price":"1759.20000000"})", p));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1759.2, p);
    TEST_ASSERT_FALSE(parse_binance_price(R"({"code":-1121,"msg":"Invalid symbol."})", p));
}

static void test_countdown() {
    char b[16];
    fmt_countdown(42000, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("0:42", b);
    fmt_countdown(41200, b, sizeof b);  TEST_ASSERT_EQUAL_STRING("0:42", b);  // rounds up: never shows 0:00 early
    fmt_countdown(172000, b, sizeof b); TEST_ASSERT_EQUAL_STRING("2:52", b);
    fmt_countdown(3600000, b, sizeof b); TEST_ASSERT_EQUAL_STRING("60:00", b);
    fmt_countdown(0, b, sizeof b);      TEST_ASSERT_EQUAL_STRING("...", b);  // due / fetching
    fmt_countdown(-47000, b, sizeof b); TEST_ASSERT_EQUAL_STRING("...", b);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_wei);
    RUN_TEST(test_eth_rpc);
    RUN_TEST(test_eth_batch);
    RUN_TEST(test_fiat);
    RUN_TEST(test_esplora);
    RUN_TEST(test_solana);
    RUN_TEST(test_klines);
    RUN_TEST(test_tickers);
    RUN_TEST(test_addresses);
    RUN_TEST(test_format);
    RUN_TEST(test_countdown);
    return UNITY_END();
}
