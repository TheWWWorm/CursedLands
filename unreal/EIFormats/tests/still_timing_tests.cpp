#include "../EIFormats_still_timing.h"
#include "ei_test.h"
#include <limits>
using namespace ei;
EI_TEST_CASE(testStillTimingComplete,"still submission complete slow frames retained") {
 still_timing::Buffer<16> b;b.arm(20);b.observe(100,1);b.observe(101,1.01);b.observe(102,12);b.observe(103,21);
 CHECK(b.complete());CHECK(b.count==4);CHECK(b.raw[2].wall-b.raw[1].wall>8);CHECK(b.lastWall-b.firstWall==20);CHECK(!b.closed);
 b.stop();CHECK(b.complete()&&b.closed);auto n=b.count;b.observe(104,22);CHECK(b.count==n&&b.late==1);
}
EI_TEST_CASE(testStillTimingFrameIdentity,"still submission duplicate missing backwards rejected") {
 still_timing::Buffer<8> b;b.arm();b.observe(10,1);b.observe(10,2);CHECK(b.phase==still_timing::Phase::Invalid&&b.duplicates==1&&b.count==2);CHECK(b.raw[1].frame==10);
 b.arm();b.observe(10,1);b.observe(13,2);CHECK(b.phase==still_timing::Phase::Invalid&&b.gaps==2&&b.count==2);CHECK(b.raw[1].frame==13);
 b.arm();b.observe(10,1);b.observe(9,2);CHECK(b.phase==still_timing::Phase::Invalid&&b.backwards==1&&b.count==2);
}
EI_TEST_CASE(testStillTimingClock,"still submission monotonic finite clock required") {
 still_timing::Buffer<8> b;
 for(double v:{1.,.9,std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::infinity()}){b.arm();b.observe(1,1);b.observe(2,v);CHECK(b.phase==still_timing::Phase::Invalid&&b.count==2);}
 b.arm();b.observe(1,1);b.observe(2,32);CHECK(b.phase==still_timing::Phase::Invalid&&b.count==2&&b.raw[1].wall==32);
 b.arm();b.observe(100,std::numeric_limits<double>::quiet_NaN());CHECK(b.phase==still_timing::Phase::Invalid&&b.count==1);
}
EI_TEST_CASE(testStillTimingCapacity,"still submission bounded overflow retains rejected event") {
 still_timing::Buffer<3>b;b.arm();for(unsigned i=0;i<4;++i)b.observe(i,double(i));CHECK(b.count==3&&b.overflow==1);CHECK(b.rejectedPresent&&b.rejected.frame==3&&b.rejected.wall==3);CHECK(b.phase==still_timing::Phase::Invalid);
 b.observe(5,21);CHECK(b.count==3&&!b.complete());
}
EI_TEST_CASE(testStillTimingLifetime,"still submission premature stop late write and reuse") {
 still_timing::Buffer<8>b;b.arm();b.observe(1,1);b.stop();CHECK(b.closed&&b.phase==still_timing::Phase::Invalid);b.observe(2,2);CHECK(b.late==1&&b.count==1);
 b.arm();CHECK(b.count==0&&b.late==0&&!b.closed);b.observe(3,4);b.observe(4,24);CHECK(b.complete());b.stop();CHECK(b.closed&&b.complete());
}
EI_TEST_CASE(testStillTimingBadConfig,"still submission invalid configuration and frame wrap") {
 still_timing::Buffer<8>b;for(double d:{0.,-1.,std::numeric_limits<double>::infinity()}){b.arm(d);CHECK(b.phase==still_timing::Phase::Invalid);}
 still_timing::Buffer<1>tiny;tiny.arm();CHECK(tiny.phase==still_timing::Phase::Invalid);
 b.arm();b.observe(std::numeric_limits<std::uint64_t>::max(),1);b.observe(0,2);CHECK(b.phase==still_timing::Phase::Invalid&&b.backwards==1);
}
