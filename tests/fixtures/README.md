# Fixtures

- `xixiapi_usage_observed_subset_2026-12-19.json`: a reduced shape from a real HTTP 200 response to `GET https://xixiapi.io/v1/usage` using the locally configured xixiapi key. `daily_usage` and `usage` were emptied because they contain unrelated account metrics; no key, token, or account identifier is stored. This fixture anchors the six-decimal `remaining` field (`14.995004`, `unit: USD`) with `isValid: true`, `mode: unrestricted` and `planName: 钱包余额`.

The real endpoint returned 7 fractional digits on a later sample (14.8092749). The parser stores micro-units (6 decimals) and rounds one extra digit when formatting; this is a display-level approximation smaller than one millionth of a currency unit.

- `deepseek_balance_observed_2026-12-19.json`: actual HTTP 200 response body from the official `GET https://api.deepseek.com/user/balance` using the user-provided API key (no key is stored). It records `is_available: true`, `currency: CNY`, `total_balance: 7.08`, `granted_balance: 0.00`, `topped_up_balance: 7.08`. The firmware's existing selftest already exercises the same schema with another CNY amount.
