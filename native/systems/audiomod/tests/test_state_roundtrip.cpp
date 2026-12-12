// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A world mid-fade, a motor mid-glide and an analyzer survive save and load.
#include "tests/am_fixture.hpp"

int main()
{
    Bank bank;
    bank.bus(bank.parameter(AGES_AM_PARAM_PLAIN, 1.0f), 1.0f);
    bank.mix(1, {{0, 0.0f, 2.0f, 1.0f}});

    std::vector<uint8_t> blob;
    ages_am_world w = {};

    /* One RPM curve component that glides toward 0.6. */
    ages_am_motor_component component = {};
    component.kind = AGES_AM_MOTOR_RPM_CURVE;
    component.flags = AGES_AM_MF_ENABLED;
    component.gear_count = 1;
    component.p[AGES_AM_P_RPM_INTERP_SPEED] = 1.0f;
    const ages_am_gear gear = {1.0f, 36.0f, 0u, 2u};
    const ages_am_curve_key keys[2] = {{0.0f, 0.2f}, {1.0f, 1.0f}};
    const ages_am_motor_desc motor_desc = {sizeof(ages_am_motor_desc), 1u, &component, &gear, keys, 1u, 1u, 2u, 0u};
    ages_am_motor motor = {};
    ages_am_motor_input input = {};
    input.speed = 5.0f;
    input.flags = AGES_AM_IN_CAN_SHIFT;
    ages_am_motor_output out = {};
    const ages_am_motors_packet packet = {&motor, &input, &out, 0.1f, 1u};

    ages_am_analyzer_desc meter_desc = {};
    meter_desc.size = sizeof meter_desc;
    meter_desc.version = 1;
    meter_desc.kind = AGES_AM_ANALYZER_METER;
    meter_desc.channels = 1;
    meter_desc.sample_rate = 48000;
    ages_am_analyzer meter = {};
    const std::vector<float> samples(480, 0.5f);
    {
        Plugin p;
        p.bank(1, bank);
        w = p.world(1);
        CHECK(p.api->mix_activate(p.ctx, w, 1) == AGES_OK);
        p.update(w, 0.5);
        CHECK_NEAR(p.bus(w, 1), 0.75f, 1e-5);
        CHECK(p.api->motor_create(p.ctx, &motor_desc, &motor) == AGES_OK);
        CHECK(p.api->motors_update(p.ctx, &packet, 0, 1) == AGES_OK);
        CHECK_NEAR(out.rpm, 0.06f, 1e-5);
        CHECK(p.api->analyzer_create(p.ctx, &meter_desc, &meter) == AGES_OK);
        blob = p.save();
    }
    {
        Plugin p;
        CHECK(p.desc->state_load(p.ctx, blob.data(), blob.size()) == AGES_ERR_NOT_FOUND); /* bank missing */
        p.bank(1, bank);
        CHECK(p.desc->state_load(p.ctx, blob.data(), blob.size()) == AGES_OK);
        p.update(w, 0.5);
        CHECK_NEAR(p.bus(w, 1), 0.5f, 1e-5);
        CHECK(p.save().size() == blob.size());
        CHECK(p.api->motors_update(p.ctx, &packet, 0, 1) == AGES_OK);
        CHECK_NEAR(out.rpm, 0.114f, 1e-5);
        CHECK(p.api->analyzer_push(p.ctx, meter, samples.data(), 480u) == AGES_OK);
    }
    return 0;
}
