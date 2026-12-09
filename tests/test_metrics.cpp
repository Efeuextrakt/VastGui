#include "Fixtures.hpp"
#include "doctest/doctest.h"
#include "logic/Metrics.hpp"

#include <cmath>
#include <limits>

using namespace vast;

TEST_SUITE("Metrics") {
    TEST_CASE("TFLOPS/$/hr and DLP/$/hr") {
        const Offer o = fixtures::makeOffer(1, "RTX 4090", 1, 0.5, 100.0, 50.0);
        CHECK(tflopsPerDollar(o).value() == doctest::Approx(200.0));
        CHECK(dlpPerDollar(o).value() == doctest::Approx(100.0));
    }

    TEST_CASE("credit run-out time") {
        CHECK(creditRunOutHours(10.0, 1.0, {}).value() == doctest::Approx(10.0));
        CHECK_FALSE(creditRunOutHours(10.0, 0.0, {}).has_value());  // nothing billed: never runs out
        CHECK(creditRunOutHours(0.0, 1.0, {}).value() == doctest::Approx(0.0));
        // A prepaid instance joins after 4 h at 1.5 $/hr: 4 h * 1 = 4, then 6 / 2.5 = 2.4 h more.
        CHECK(creditRunOutHours(10.0, 1.0, {{4.0, 1.5}}).value() == doctest::Approx(6.4));
        // Credit is gone before the prepaid credit ends.
        CHECK(creditRunOutHours(3.0, 1.0, {{4.0, 1.5}}).value() == doctest::Approx(3.0));
        // Only prepaid instances: nothing is billed until the first one's credit ends after 2 h; 0.5 $/hr for 8 h
        // uses 4 of 5, then 1 $/hr for the last 1 -> 11 h.
        CHECK(creditRunOutHours(5.0, 0.0, {{10.0, 0.5}, {2.0, 0.5}}).value() == doctest::Approx(11.0));
    }

    TEST_CASE("offer price matches the vast.ai console") {
        // Real interruptible offer: dph_total = min bid + disk; the console adds 5 % of the GPU price (suggested bid).
        json j = {{"id", 55097271}, {"dph_total", 0.3481}, {"min_bid", 0.3333}, {"avail_vol_dph", 0.0004},
                  {"search", {{"gpuCostPerHour", 0.3333}, {"diskHour", 0.0148}, {"totalHour", 0.3481},
                              {"discountedTotalPerHour", 0.3481}}}};
        Offer o = j.get<Offer>();
        CHECK(o.priceHr.value() == doctest::Approx(0.3481));
        applyBidMarkup(o);
        applyBidMarkup(o);  // idempotent
        CHECK(o.bidMarkupPerHour == doctest::Approx(0.3333 * 0.05));
        CHECK(o.priceHr.value() == doctest::Approx(0.3481 + 0.3333 * 0.05));
        // A new local volume is part of the price; changing its size replaces the old volume cost.
        setNewVolumeCost(o, 100.0);
        CHECK(o.priceHr.value() == doctest::Approx(0.3481 + 0.3333 * 0.05 + 0.04));
        setNewVolumeCost(o, 0.0);
        CHECK(o.priceHr.value() == doctest::Approx(0.3481 + 0.3333 * 0.05));

        // Discounted total and SLA premium are used when present; per-dollar metrics follow the shown price.
        j = {{"id", 2}, {"dph_total", 1.0}, {"total_flops", 100.0},
             {"search", {{"discountedTotalPerHour", 0.8}, {"slaPremiumPerHour", 0.2}}}};
        o = j.get<Offer>();
        CHECK(o.priceHr.value() == doctest::Approx(1.0));
        CHECK(tflopsPerDollar(o).value() == doctest::Approx(100.0));
        j = {{"id", 3}, {"dph_total", 0.5}};
        CHECK(j.get<Offer>().priceHr.value() == doctest::Approx(0.5));
    }

    TEST_CASE("real offer fixture") {
        const Offer o = fixtures::offerFrom(fixtures::kHealthyOffer);
        CHECK(o.id == 57147106);
        CHECK(o.countryCode() == "CN");
        CHECK(tflopsPerDollar(o).value() == doctest::Approx(81.4 / 0.4759));
        CHECK(dlpPerDollar(o).value() == doctest::Approx(123.65 / 0.4759));
    }

    TEST_CASE("division by zero and missing values yield nullopt") {
        Offer o = fixtures::makeOffer(1, "RTX 4090", 1, 0.0, 80.0, 100.0);
        CHECK_FALSE(tflopsPerDollar(o).has_value());  // zero price
        CHECK_FALSE(dlpPerDollar(o).has_value());
        o.dphTotal.reset();
        o.priceHr.reset();
        CHECK_FALSE(tflopsPerDollar(o).has_value());  // missing price
        CHECK_FALSE(dlpPerDollar(o).has_value());
        o = fixtures::makeOffer(2, "RTX 4090", 1, 0.5, 0.0, 0.0);
        CHECK_FALSE(tflopsPerDollar(o).has_value());  // zero performance is not a meaningful value
        CHECK_FALSE(dlpPerDollar(o).has_value());
        o.totalFlops.reset();
        o.dlperf.reset();
        CHECK_FALSE(tflopsPerDollar(o).has_value());
        CHECK_FALSE(dlpPerDollar(o).has_value());
        o = fixtures::makeOffer(3, "RTX 4090", 1, -0.5, -10.0, std::numeric_limits<double>::quiet_NaN());
        CHECK_FALSE(tflopsPerDollar(o).has_value());
        CHECK_FALSE(dlpPerDollar(o).has_value());
        CHECK_FALSE(safeRatio(1.0, std::numeric_limits<double>::infinity()).has_value());
        CHECK_FALSE(safeRatio(std::numeric_limits<double>::infinity(), 1.0).has_value());
    }

    TEST_CASE("messy JSON: strings, nulls, missing") {
        const json arr = json::parse(fixtures::kMessyOffers);
        const Offer a = arr[0].get<Offer>();
        const Offer b = arr[1].get<Offer>();
        CHECK(a.numGpus == 2);
        CHECK(a.machineId == 11);
        CHECK(tflopsPerDollar(a).value() == doctest::Approx(71.2 / 0.40));
        CHECK_FALSE(dlpPerDollar(a).has_value());     // dlperf null
        CHECK_FALSE(tflopsPerDollar(b).has_value());  // dph 0
        CHECK(a.reliability.value() == doctest::Approx(0.97));
        CHECK(b.reliability.value() == doctest::Approx(0.99));
    }

    TEST_CASE("formatting shows an em dash for missing values") {
        CHECK(formatMetric(std::nullopt, 4) == std::string(kMissing));
        CHECK(formatMetric(0.012345, 4) == "0.0123");
        CHECK(formatMetric(std::numeric_limits<double>::quiet_NaN(), 2) == std::string(kMissing));
    }

    TEST_CASE("colour ranks: 0 = best (most per dollar), 1 = worst") {
        std::vector<Offer> offers{
            fixtures::makeOffer(1, "RTX 4090", 1, 1.0, 100.0, 100.0),  // 100 TFLOPS/$/hr
            fixtures::makeOffer(2, "RTX 4090", 1, 2.0, 100.0, 100.0),  // 50
            fixtures::makeOffer(3, "RTX 4090", 1, 4.0, 100.0, 100.0),  // 25
            fixtures::makeOffer(4, "RTX 4090", 1, 1.0, 0.0, 0.0),      // missing
        };
        const auto m = computeMetrics(offers);
        REQUIRE(m.size() == 4);
        CHECK(*m[0].rankTflopsPerDollar == doctest::Approx(0.0));
        CHECK(*m[1].rankTflopsPerDollar == doctest::Approx(0.5));
        CHECK(*m[2].rankTflopsPerDollar == doctest::Approx(1.0));
        CHECK_FALSE(m[3].rankTflopsPerDollar.has_value());
        CHECK(*m[0].rankDlpPerDollar == doctest::Approx(0.0));
        CHECK(*m[2].rankDlpPerDollar == doctest::Approx(1.0));
        CHECK_FALSE(m[3].rankDlpPerDollar.has_value());
    }

    TEST_CASE("percentile rank ties and single values") {
        const std::vector<double> sorted{1.0, 2.0, 2.0, 3.0};
        CHECK(percentileRank(2.0, sorted) == doctest::Approx(0.5));
        CHECK(percentileRank(1.0, sorted) == doctest::Approx(0.0));
        CHECK(percentileRank(3.0, sorted) == doctest::Approx(1.0));
        const std::vector<double> one{5.0};
        CHECK(percentileRank(5.0, one) == doctest::Approx(0.0));
    }

    TEST_CASE("median") {
        CHECK_FALSE(median({}).has_value());
        CHECK(median({3.0, 1.0, 2.0}).value() == doctest::Approx(2.0));
        CHECK(median({4.0, 1.0, 2.0, 3.0}).value() == doctest::Approx(2.5));
    }

    TEST_CASE("sorting keeps missing values last in both directions") {
        std::vector<Offer> offers{
            fixtures::makeOffer(1, "RTX 4090", 1, 2.0, 100.0, 100.0),  // 50
            fixtures::makeOffer(2, "RTX 4090", 1, 1.0, 0.0, 100.0),    // missing
            fixtures::makeOffer(3, "RTX 4090", 1, 1.0, 100.0, 100.0),  // 100
        };
        const auto m = computeMetrics(offers);
        const auto desc = sortedOrder(offers, m, SortKey::TflopsPerDollar, true);
        CHECK(desc == std::vector<std::size_t>{2, 0, 1});
        const auto asc = sortedOrder(offers, m, SortKey::TflopsPerDollar, false);
        CHECK(asc == std::vector<std::size_t>{0, 2, 1});
    }

    TEST_CASE("deverified offers need both Unverified and its Deverified sub-option") {
        const Offer dev = fixtures::makeOffer(1, "RTX 4090", 1, 0.5, 80.0, 100.0, 0.99, "deverified");
        const Offer unv = fixtures::makeOffer(2, "RTX 4090", 1, 0.5, 80.0, 100.0, 0.99, "unverified");
        SearchFilters f;
        CHECK_FALSE(passesVerificationFilter(dev, f));
        CHECK(passesVerificationFilter(unv, f));
        f.showDeverified = true;  // sub-option alone has no effect
        CHECK_FALSE(passesVerificationFilter(dev, f));
        f.showUnverified = true;
        CHECK(passesVerificationFilter(dev, f));
        f.showDeverified = false;
        CHECK_FALSE(passesVerificationFilter(dev, f));
    }

    TEST_CASE("reserved discount matches the server and the web console") {
        // Measured on POST /bundles/ (type=reserved) with credit_discount_max 0.4.
        CHECK(reservedDiscount(0.4, 7.0 / 30.0) == doctest::Approx(0.0757).epsilon(0.01));
        CHECK(reservedDiscount(0.4, 1) == doctest::Approx(0.2));
        CHECK(reservedDiscount(0.4, 3) == doctest::Approx(0.3));
        CHECK(reservedDiscount(0.4, 6) == doctest::Approx(0.3429).epsilon(0.001));
        CHECK(reservedDiscount(0.15, 1) == doctest::Approx(0.075));
        CHECK(reservedDiscount(0.0, 6) == 0.0);
        // Web console: $0.496/hr, host max 50% -> 1 month "$267.69 (Save 25%) $0.372/hr", badge "Save 43%" (6 months).
        const auto p1 = reservedPlanForMonths(0.496, 0.5, 1);
        CHECK(p1.discount == doctest::Approx(0.25));
        CHECK(p1.ratePerHour == doctest::Approx(0.372));
        CHECK(p1.amount == doctest::Approx(267.84));
        CHECK(reservedPlanForMonths(0.496, 0.5, 6).discount == doctest::Approx(0.4286).epsilon(0.001));
        // Inverse: the amount of a plan buys exactly that plan.
        for (double months : {0.25, 1.0, 3.0, 6.0}) {
            const auto plan = reservedPlanForMonths(1.25, 0.4, months);
            const auto back = reservedPlanForAmount(1.25, 0.4, plan.amount);
            REQUIRE(back.has_value());
            CHECK(back->months == doctest::Approx(months));
            CHECK(back->discount == doctest::Approx(plan.discount));
        }
        CHECK_FALSE(reservedPlanForAmount(0.0, 0.4, 100).has_value());
        CHECK_FALSE(reservedPlanForAmount(1.0, 0.4, 0).has_value());
        CHECK(reservedPlanForAmount(1.0, 0.0, 720)->months == doctest::Approx(1.0));  // no discount: plain hours
    }

    TEST_CASE("reserved offers are priced for the reserve period, like the server") {
        // POST /bundles/ type=reserved with duration>=30 days (RTX A4000) and >=180 days (RTX 4070).
        json j = {{"id", 1}, {"dph_total", 0.0856296}, {"credit_discount_max", 0.4}, {"storage_cost", 0.2},
                  {"verification", "verified"},
                  {"search", {{"gpuCostPerHour", 0.0826667}, {"diskHour", 0.0029630}, {"totalHour", 0.0856296},
                              {"discountedTotalPerHour", 0.0856296}, {"slaPremiumPerHour", 0.0}}}};
        Offer o = j.get<Offer>();
        applyReservePeriod(o, 1.0);
        CHECK(o.reserveDiscount == doctest::Approx(0.2));
        CHECK(o.priceHr.value() == doctest::Approx(0.0690963).epsilon(1e-4));
        applyReservePeriod(o, 3.0);  // re-pricing for another period starts from the list price
        CHECK(o.priceHr.value() == doctest::Approx(0.0856296 - 0.0826667 * 0.3).epsilon(1e-4));

        j["dph_total"] = 0.1407407;
        j["credit_discount_max"] = 0.2;
        j["search"]["gpuCostPerHour"] = 0.12;
        Offer o6 = j.get<Offer>();
        applyReservePeriod(o6, 6.0);
        CHECK(o6.priceHr.value() == doctest::Approx(0.1201693).epsilon(1e-4));

        // Prepay plan for the rental: GPU + storage for the dialog's disk size, for the offer's period.
        const auto plan = offerReservePlan(o6, 36.0);
        REQUIRE(plan.has_value());
        CHECK(plan->months == doctest::Approx(6.0));
        CHECK(plan->amount == doctest::Approx(reservedPlanForMonths(0.12 + 0.2 * 36.0 / 720.0, 0.2, 6.0).amount));

        // vast.ai gives no reserved discount on unverified machines, whatever their credit_discount_max.
        j["verification"] = "unverified";
        Offer unverified = j.get<Offer>();
        applyReservePeriod(unverified, 6.0);
        CHECK(unverified.reserveDiscount == 0.0);
        CHECK(unverified.priceHr == j.get<Offer>().priceHr);
        j["verification"] = "verified";

        // Without credit_discount_max the server's price stays, and there is nothing to prepay.
        j.erase("credit_discount_max");
        Offer none = j.get<Offer>();
        applyReservePeriod(none, 6.0);
        CHECK(none.reserveMonths == 0.0);
        CHECK(none.priceHr.value() == doctest::Approx(0.0856296));
        CHECK_FALSE(offerReservePlan(none, 16.0).has_value());
    }

    TEST_CASE("higher-is-better ranks: missing values and single values stay uncoloured") {
        const std::vector<std::optional<double>> three{50.0, std::nullopt, 100.0};
        const auto r = higherIsBetterRanks(three);
        REQUIRE(r.size() == 3);
        CHECK(*r[0] == doctest::Approx(1.0f));  // worst
        CHECK_FALSE(r[1].has_value());
        CHECK(*r[2] == doctest::Approx(0.0f));  // best
        const std::vector<std::optional<double>> one{42.0, std::nullopt};
        const auto r1 = higherIsBetterRanks(one);
        CHECK_FALSE(r1[0].has_value());
        CHECK_FALSE(r1[1].has_value());
    }

    TEST_CASE("merging search samples: one offer per machine + GPU count, cheapest wins") {
        auto offer = [](std::int64_t id, std::int64_t machine, int gpus, double dph) {
            Offer o = fixtures::makeOffer(id, "RTX 4090", gpus, dph, 80.0, 100.0);
            o.machineId = machine;
            return o;
        };
        // Same machine, 2-GPU bundle with a different id (other GPU subset) in the second sample.
        std::vector<std::vector<Offer>> samples{
            {offer(1, 500, 1, 0.30), offer(2, 500, 2, 0.60), offer(3, 600, 1, 0.20)},
            {offer(11, 500, 2, 0.58), offer(12, 700, 4, 1.20), offer(13, 500, 1, 0.30)},
        };
        const auto merged = mergeOfferSamples(samples);
        REQUIRE(merged.size() == 4);
        CHECK(merged[0].id == 1);   // first seen kept on equal price
        CHECK(merged[1].id == 11);  // cheaper duplicate replaces the earlier one, position stays
        CHECK(merged[2].id == 3);
        CHECK(merged[3].id == 12);

        Offer noMachine = offer(99, 0, 1, 0.1);
        noMachine.machineId.reset();
        CHECK(mergeOfferSamples({{noMachine}, {noMachine}}).size() == 1);  // falls back to the offer id
        CHECK(mergeOfferSamples({}).empty());
    }

    TEST_CASE("sort ties are ordered by machine, so equal values don't swap between searches") {
        std::vector<Offer> a{fixtures::makeOffer(5, "RTX 4090", 1, 1.0, 100.0, 100.0),
                             fixtures::makeOffer(3, "RTX 4090", 1, 1.0, 100.0, 100.0)};
        std::vector<Offer> b{a[1], a[0]};  // same offers, arrival order swapped
        const auto oa = sortedOrder(a, computeMetrics(a), SortKey::Price, false);
        const auto ob = sortedOrder(b, computeMetrics(b), SortKey::Price, false);
        CHECK(a[oa[0]].id == 3);
        CHECK(b[ob[0]].id == 3);
    }

    TEST_CASE("incompatible: offer fails the template's requirements") {
        Offer o = fixtures::makeOffer(1, "RTX 4090", 1, 0.5, 80.0, 100.0, 0.99, "verified");
        o.raw["cuda_max_good"] = 12.1;
        o.raw["gpu_ram"] = 24564;
        o.raw["driver_version"] = "535.104.05";
        SearchFilters f;
        CHECK_FALSE(isIncompatible(o, f));  // no template requirement

        // CUDA from the image tag.
        f.templateRequirements = templateRequirements("null", "vastai/pytorch:2.5-cuda12.4");
        CHECK(requiredMinCuda(f.templateRequirements) == doctest::Approx(12.4));
        CHECK(isIncompatible(o, f));
        CHECK(incompatibleReason(o, f).find("cuda_max_good >= 12.4") != std::string::npos);
        o.raw["cuda_max_good"] = 12.4;
        CHECK_FALSE(isIncompatible(o, f));  // equal is compatible
        CHECK(incompatibleReason(o, f).empty());

        // extra_filters as a JSON object (API format, gpu_ram in MB) - availability keys are ignored.
        f.templateRequirements = templateRequirements(R"({"gpu_ram": {"gte": 40000}, "verified": {"eq": true}})", "img:latest");
        CHECK(describeRequirements(f.templateRequirements) == std::vector<std::string>{"gpu_ram >= 40000"});
        CHECK(isIncompatible(o, f));
        o.raw["gpu_ram"] = 81920;
        CHECK_FALSE(isIncompatible(o, f));

        // extra_filters as a vastai query string, merged with the image-tag CUDA (stricter one wins).
        f.templateRequirements = templateRequirements("cuda_vers>=11.8 driver_version>=550", "img:cuda-12.6-runtime");
        CHECK(requiredMinCuda(f.templateRequirements) == doctest::Approx(12.6));
        const auto unmet = unmetRequirements(o, f.templateRequirements);
        CHECK(unmet.size() == 2);  // CUDA 12.4 < 12.6 and driver 535 < 550

        // Fields the offer does not report are not judged; no requirements at all -> nothing incompatible.
        o.raw.erase("cuda_max_good");
        o.raw.erase("driver_version");
        CHECK_FALSE(isIncompatible(o, f));
        f.templateRequirements = templateRequirements("", "docker.io/me/app:latest");
        CHECK(f.templateRequirements.empty());
    }

    TEST_CASE("billing: v1 invoices and charges merge into balance-signed rows and daily totals") {
        const double day = 86400.0;
        const double d0 = 1767225600.0;  // 2026-01-01 00:00 UTC
        // Shapes from the vast.ai API reference (GET /api/v1/invoices/, GET /api/v0/charges/).
        const json invoices = json::array({
            {{"start", d0 + 3 * day + 100}, {"end", d0 + 3 * day + 400}, {"type", "credit"}, {"source", "stripe"},
             {"description", "Manual Billing"}, {"amount", -25.0},
             {"metadata", {{"invoice_id", 2185418}, {"service", "stripe_payments"}}}, {"items", json::array()}},
            {{"start", d0 + 1 * day}, {"end", nullptr}, {"type", "credit"}, {"amount", 0.0}},  // dropped
        });
        const json charges = json::array({
            // Contract started before the range: only the 4 days inside it carry the charge.
            {{"start", d0 - 10 * day}, {"end", d0 + 3 * day + 5}, {"type", "instance"}, {"source", "instance-123"},
             {"description", "Instance 123 Charges"}, {"amount", 8.0}, {"metadata", {{"label", "train"}}},
             {"items", json::array({{{"type", "gpu"}, {"description", "96.000 hours at $0.070/hour"}, {"amount", 6.72}},
                                    {{"type", "disk"}, {"amount", 1.28}}})}},
        });

        const BillingSummary s = summarizeBilling(invoices, charges, d0, d0 + 30 * day);
        REQUIRE(s.rows.size() == 2);
        CHECK(s.rows[0]["kind"] == "invoice");  // newest first
        CHECK(s.rows[0]["amount"].get<double>() == doctest::Approx(25.0));
        CHECK(s.rows[0]["service"] == "stripe_payments");
        CHECK(s.rows[1]["kind"] == "charge");
        CHECK(s.rows[1]["amount"].get<double>() == doctest::Approx(-8.0));
        CHECK(s.rows[1]["label"] == "train");
        CHECK(s.rows[1]["details"] == "gpu: 96.000 hours at $0.070/hour; disk: 1.28");
        CHECK_FALSE(s.rows[1].contains("items"));
        CHECK(s.credits == doctest::Approx(25.0));
        CHECK(s.charges == doctest::Approx(8.0));

        REQUIRE(s.days.size() == 4);
        CHECK(s.days.front() == doctest::Approx(d0));
        CHECK(s.days.back() == doctest::Approx(d0 + 3 * day));
        for (double c : s.dayCharges) CHECK(c == doctest::Approx(2.0));
        CHECK(s.dayCredits.back() == doctest::Approx(25.0));

        // Transfers and payouts keep the sign the API reports.
        const json payout = json::array({{{"start", d0}, {"type", "payout"}, {"amount", -40.0}}});
        CHECK(summarizeBilling(payout, json::array()).rows[0]["amount"].get<double>() == doctest::Approx(-40.0));
    }
}
