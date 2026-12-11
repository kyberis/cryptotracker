#include "state.h"

double asset_value(const PortfolioState &s, cw::Asset a) {
    const AssetState &as = s.assets[a];
    return as.price_ok ? as.balance * as.price : 0.0;
}

double portfolio_total(const PortfolioState &s) {
    double t = 0;
    for (int a = 0; a < cw::ASSET_COUNT; ++a) t += asset_value(s, (cw::Asset)a);
    return t;
}

double portfolio_total_prev24(const PortfolioState &s) {
    double t = 0;
    for (int a = 0; a < cw::ASSET_COUNT; ++a) {
        const AssetState &as = s.assets[a];
        if (as.price_ok) t += as.balance * as.price / (1.0 + as.change_pct / 100.0);
    }
    return t;
}
