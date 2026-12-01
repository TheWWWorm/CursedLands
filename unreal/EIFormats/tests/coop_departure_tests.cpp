#include "../EIFormats_coop_departure.h"
#include "ei_test.h"
EI_TEST_CASE(coopDepartureSavedReceipt,"departure requires each exact saved receipt rather than transport acceptance") {
    using D=ei::coop::Departure;D d;CHECK(d.state(0)==D::State::Idle);
    d.begin(7,100);CHECK(d.expect(11,42));CHECK(d.expect(12,58));
    CHECK(!d.expect(11,99));CHECK(!d.expect(0,42));
    d.progress(11,100,101);d.progress(12,100,101);
    CHECK(d.state(101)==D::State::Waiting); // all transport parts may be accepted
    CHECK(!d.receipt(11,6,42,true));CHECK(!d.receipt(11,7,41,true));CHECK(!d.receipt(11,7,43,true));
    CHECK(!d.receipt(99,7,42,true));CHECK(d.receipt(11,7,42,true));
    CHECK(!d.receipt(11,7,42,false));CHECK(d.state(102)==D::State::Waiting);
    CHECK(d.receipt(12,7,58,true));CHECK(d.state(102)==D::State::Complete);
    d.disconnected(12);CHECK(d.state(103)==D::State::Complete);
    d.reset();CHECK(d.state(103)==D::State::Idle);
}
EI_TEST_CASE(coopDepartureFailure,"departure fails closed on save failure disconnect or stalled peer") {
    using D=ei::coop::Departure;D d;d.begin(1,0,5);CHECK(d.expect(1,1));
    CHECK(d.receipt(1,1,1,false));CHECK(d.state(0)==D::State::Failed);
    CHECK(!d.receipt(1,1,1,true));
    d.begin(2,0,5);CHECK(d.expect(1,2));CHECK(d.expect(2,3));
    d.progress(1,1,4);CHECK(d.state(4)==D::State::Waiting);
    CHECK(d.state(5)==D::State::Failed); // busy peer cannot keep stalled peer alive
    d.begin(3,0,5);CHECK(d.expect(1,4));d.progress(1,1,4);d.progress(1,1,8);
    CHECK(d.state(9)==D::State::Failed); // duplicate ACK is not new progress
    d.begin(4,0,5);CHECK(d.expect(1,5));d.disconnected(1);CHECK(d.state(0)==D::State::Failed);
    d.begin(5,0,5);CHECK(d.state(0)==D::State::Complete); // no guests need a save
}
EI_TEST_CASE(coopDepartureLongTransfer,"departure permits a long bounded transfer only while every peer advances") {
    using D=ei::coop::Departure;D d;d.begin(9,0,5);CHECK(d.expect(1,8));
    for(int part=1;part<=100;++part){d.progress(1,part,part*4);CHECK(d.state(part*4)==D::State::Waiting);}
    CHECK(d.receipt(1,9,8,true));CHECK(d.state(401)==D::State::Complete);
}
