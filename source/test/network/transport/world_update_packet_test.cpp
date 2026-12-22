import std;
import star.byte_array;
import star.net_packets;

#include "gtest/gtest.h"

using namespace Star;

TEST(UniverseConnections, WorldUpdatePacketsTransferRvaluesAndCopyLvalues) {
    ByteArray parameters(4096, 'p');
    auto parametersAllocation = parameters.span().data();
    WorldParametersUpdatePacket movedParameters(std::move(parameters));
    EXPECT_EQ(movedParameters.parametersData.span().data(), parametersAllocation);
    EXPECT_TRUE(parameters.empty());
    WorldParametersUpdatePacket copiedParameters(movedParameters.parametersData);
    EXPECT_NE(copiedParameters.parametersData.span().data(), parametersAllocation);
    EXPECT_EQ(copiedParameters.parametersData, movedParameters.parametersData);

    ByteArray delta(4096, 'd');
    auto deltaAllocation = delta.span().data();
    WorldClientStateUpdatePacket movedDelta(std::move(delta));
    EXPECT_EQ(movedDelta.worldClientStateDelta.span().data(), deltaAllocation);
    EXPECT_TRUE(delta.empty());
    WorldClientStateUpdatePacket copiedDelta(movedDelta.worldClientStateDelta);
    EXPECT_NE(copiedDelta.worldClientStateDelta.span().data(), deltaAllocation);
    EXPECT_EQ(copiedDelta.worldClientStateDelta, movedDelta.worldClientStateDelta);
}
