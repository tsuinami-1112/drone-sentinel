/*
Copyright (C) 2019 Intel Corporation

SPDX-License-Identifier: Apache-2.0

Open Drone ID C Library

Maintainer:
Gabriel Cox
gabriel.c.cox@intel.com
*/

#include "opendroneid.h"
#include <math.h>
#include <stdio.h>
#define ENABLE_DEBUG 1

const float SPEED_DIV[2] = {0.25f, 0.75f};
const float VSPEED_DIV = 0.5f;
const int32_t LATLON_MULT = 10000000;
const float ALT_DIV = 0.5f;
const int ALT_ADDER = 1000;

static char *safe_dec_copyfill(char *dstStr, const char *srcStr, int dstSize);
static int intRangeMax(int64_t inValue, int startRange, int endRange);
static int intInRange(int inValue, int startRange, int endRange);

/**
* Initialize basic ID data fields to their default values
*
* @param data (non encoded/packed) structure
*/
void odid_initBasicIDData(ODID_BasicID_data *data)
{
    if (!data)
        return;
    memset(data, 0, sizeof(ODID_BasicID_data));
}

/**
* Initialize location data fields to their default values
*
* @param data (non encoded/packed) structure
*/
void odid_initLocationData(ODID_Location_data *data)
{
    if (!data)
        return;
    memset(data, 0, sizeof(ODID_Location_data));
    data->Direction = INV_DIR;
    data->SpeedHorizontal = INV_SPEED_H;
    data->SpeedVertical = INV_SPEED_V;
    data->AltitudeBaro = INV_ALT;
    data->AltitudeGeo = INV_ALT;
    data->Height = INV_ALT;
}

/**
* Initialize authorization data fields to their default values
*
* @param data (non encoded/packed) structure
*/
void odid_initAuthData(ODID_Auth_data *data)
{
    if (!data)
        return;
    memset(data, 0, sizeof(ODID_Auth_data));
}

/**
* Initialize self ID data fields to their default values
*
* @param data (non encoded/packed) structure
*/
void odid_initSelfIDData(ODID_SelfID_data *data)
{
    if (!data)
        return;
    memset(data, 0, sizeof(ODID_SelfID_data));
}

/**
* Initialize system data fields to their default values
*
* @param data (non encoded/packed) structure
*/

void odid_initSystemData(ODID_System_data *data)
{
    if (!data)
        return;
    memset(data, 0, sizeof(ODID_System_data));
    data->AreaCount = 1;
    data->AreaCeiling = INV_ALT;
    data->AreaFloor = INV_ALT;
    data->OperatorAltitudeGeo = INV_ALT;
}

/**
* Initialize operator ID data fields to their default values
*
* @param data (non encoded/packed) structure
*/

void odid_initOperatorIDData(ODID_OperatorID_data *data)
{
    if (!data)
        return;
    memset(data, 0, sizeof(ODID_OperatorID_data));
}

/**
* Initialize message pack data fields to their default values
*
* @param data (non encoded/packed) structure
*/

void odid_initMessagePackData(ODID_MessagePack_data *data)
{
    if (!data)
        return;
    memset(data, 0, sizeof(ODID_MessagePack_data));
    data->SingleMessageSize = ODID_MESSAGE_SIZE;
}

/**
* Initialize UAS data fields to their default values
*
* @param data (non encoded/packed) structure
*/

void odid_initUasData(ODID_UAS_Data *data)
{
    if (!data)
        return;
    for (int i = 0; i < ODID_BASIC_ID_MAX_MESSAGES; i++) {
        data->BasicIDValid[i] = 0;
        odid_initBasicIDData(&data->BasicID[i]);
    }
    data->LocationValid = 0;
    odid_initLocationData(&data->Location);
    for (int i = 0; i < ODID_AUTH_MAX_PAGES; i++) {
        data->AuthValid[i] = 0;
        odid_initAuthData(&data->Auth[i]);
    }
    data->SelfIDValid = 0;
    odid_initSelfIDData(&data->SelfID);
    data->SystemValid = 0;
    odid_initSystemData(&data->System);
    data->OperatorIDValid = 0;
    odid_initOperatorIDData(&data->OperatorID);
}

/**
* Encode direction as defined by Open Drone ID
*
* The encoding method uses 8 bits for the direction in degrees and
* one extra bit for indicating the East/West direction.
*
* @param Direcction in degrees. 0 <= x < 360. Route course based on true North
* @param EWDirection Bit flag indicating whether the direction is towards
                     East (0 - 179 degrees) or West (180 - 359)
* @return Encoded Direction in a single byte
*/
static uint8_t encodeDirection(float Direction, uint8_t *EWDirection)
{
    unsigned int direction_int = (unsigned int) roundf(Direction);
    if (direction_int < 180) {
        *EWDirection = 0;
    } else {
        *EWDirection = 1;
        direction_int -= 180;
    }
    return (uint8_t) intRangeMax(direction_int, 0, UINT8_MAX);
}

/**
* Encode speed into units defined by Open Drone ID
*
* The quantization algorithm allows for speed to be stored in units of 0.25 m/s
* on the low end of the scale and 0.75 m/s on the high end of the scale.
* This allows for more precise speeds to be represented in a single Uint8 byte
* rather than using a large float value.
*
* @param Speed_data Speed (and decimal) in m/s
* @param mult a (write only) value that sets the multiplier flag
* @return Encoded Speed in a single byte or max speed if over max encoded speed.
*/
static uint8_t encodeSpeedHorizontal(float Speed_data, uint8_t *mult)
{
    if (Speed_data <= UINT8_MAX * SPEED_DIV[0]) {
        *mult = 0;
        return (uint8_t) (Speed_data / SPEED_DIV[0]);
    } else {
        *mult = 1;
        int big_value = (int) ((Speed_data - (UINT8_MAX * SPEED_DIV[0])) / SPEED_DIV[1]);
        return (uint8_t) intRangeMax(big_value, 0, UINT8_MAX);
    }
}

/**
* Encode Vertical Speed into a signed Integer ODID format
*
* @param SpeedVertical_data vertical speed (in m/s)
* @return Encoded vertical speed
*/
static int8_t encodeSpeedVertical(float SpeedVertical_data)
{
    int encValue = (int) (SpeedVertical_data / VSPEED_DIV);
    return (int8_t) intRangeMax(encValue, INT8_MIN, INT8_MAX);
}

/**
* Encode Latitude or Longitude value into a signed Integer ODID format
*
* This encodes a 64bit double into a 32 bit integer yet still maintains
* 10^7 of a degree of accuracy (about 1cm)
*
* @param LatLon_data Either Lat or Lon double float value
* @return Encoded Lat or Lon
*/
static int32_t encodeLatLon(double LatLon_data)
{
    return (int32_t) intRangeMax((int64_t) (LatLon_data * LATLON_MULT), -180 * LATLON_MULT, 180 * LATLON_MULT);
}

/**
* Encode Altitude value into an int16 ODID format
*
* This encodes a 32bit floating point altitude into an uint16 compressed
* scale that starts at -1000m.
*
* @param Alt_data Altitude to encode (in meters)
* @return Encoded Altitude
*/
static uint16_t encodeAltitude(float Alt_data)
{
    return (uint16_t) intRangeMax( (int) ((Alt_data + (float) ALT_ADDER) / ALT_DIV), 0, UINT16_MAX);
}

/**
* Encode timestamp data in ODID format
*
* This encodes a fractional seconds value into a 2 byte int16
* on a scale of tenths of seconds since after the hour.
*
* @param Seconds_data Seconds (to at least 1 decimal place) since the hour
* @return Encoded timestamp (Tenths of seconds since the hour)
*/
static uint16_t encodeTimeStamp(float Seconds_data)
{
    if (Seconds_data == INV_TIMESTAMP)
        return INV_TIMESTAMP;
    else
        return (uint16_t) intRangeMax((int64_t) roundf(Seconds_data*10), 0, MAX_TIMESTAMP * 10);
}

/**
* Encode area radius data in ODID format
*
* This encodes the area radius in meters into a 1 byte value
*
* @param Radius The radius of the drone area/swarm
* @return Encoded area radius
*/
static uint8_t encodeAreaRadius(uint16_t Radius)
{
    return (uint8_t) intRangeMax(Radius / 10, 0, 255);
}

/**
* Encode Basic ID message (packed, ready for broadcast)
*
* @param outEncoded Output (encoded/packed) structure
* @param inData     Input data (non encoded/packed) structure
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int encodeBasicIDMessage(ODID_BasicID_encoded *outEncoded, ODID_BasicID_data *inData)
{
    if (!outEncoded || !inData ||
        !intInRange(inData->IDType, 0, 15) ||
        !intInRange(inData->UAType, 0, 15))
        return ODID_FAIL;

    outEncoded->MessageType = ODID_MESSAGETYPE_BASIC_ID;
    outEncoded->ProtoVersion = ODID_PROTOCOL_VERSION;
    outEncoded->IDType = inData->IDType;
    outEncoded->UAType = inData->UAType;
    strncpy(outEncoded->UASID, inData->UASID, sizeof(outEncoded->UASID));
    memset(outEncoded->Reserved, 0, sizeof(outEncoded->Reserved));
    return ODID_SUCCESS;
}

/**
* Encode Location message (packed, ready for broadcast)
*
* @param outEncoded Output (encoded/packed) structure
* @param inData     Input data (non encoded/packed) structure
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int encodeLocationMessage(ODID_Location_encoded *outEncoded, ODID_Location_data *inData)
{
    uint8_t bitflag;
    if (!outEncoded || !inData ||
        !intInRange(inData->Status, 0, 15) ||
        !intInRange(inData->HeightType, 0, 1) ||
        !intInRange(inData->HorizAccuracy, 0, 15) ||
        !intInRange(inData->VertAccuracy, 0, 15) ||
        !intInRange(inData->BaroAccuracy, 0, 15) ||
        !intInRange(inData->SpeedAccuracy, 0, 15) ||
        !intInRange(inData->TSAccuracy, 0, 15))
        return ODID_FAIL;

    if (inData->Direction < MIN_DIR || inData->Direction > INV_DIR ||
        (inData->Direction > MAX_DIR && inData->Direction < INV_DIR))
        return ODID_FAIL;

    if (inData->SpeedHorizontal < MIN_SPEED_H || inData->SpeedHorizontal > INV_SPEED_H ||
        (inData->SpeedHorizontal > MAX_SPEED_H && inData->SpeedHorizontal < INV_SPEED_H))
        return ODID_FAIL;

    if (inData->SpeedVertical < MIN_SPEED_V || inData->SpeedVertical > INV_SPEED_V ||
        (inData->SpeedVertical > MAX_SPEED_V && inData->SpeedVertical < INV_SPEED_V))
        return ODID_FAIL;

    if (inData->Latitude < MIN_LAT || inData->Latitude > MAX_LAT ||
        inData->Longitude < MIN_LON || inData->Longitude > MAX_LON)
        return ODID_FAIL;

    if (inData->AltitudeBaro < MIN_ALT || inData->AltitudeBaro > MAX_ALT ||
        inData->AltitudeGeo < MIN_ALT || inData->AltitudeGeo > MAX_ALT ||
        inData->Height < MIN_ALT || inData->Height > MAX_ALT)
        return ODID_FAIL;

    if (inData->TimeStamp < 0 ||
        (inData->TimeStamp > MAX_TIMESTAMP && inData->TimeStamp != INV_TIMESTAMP))
        return ODID_FAIL;

    outEncoded->MessageType = ODID_MESSAGETYPE_LOCATION;
    outEncoded->ProtoVersion = ODID_PROTOCOL_VERSION;
    outEncoded->Status = inData->Status;
    outEncoded->Reserved = 0;
    outEncoded->Direction = encodeDirection(inData->Direction, &bitflag);
    outEncoded->EWDirection = bitflag;
    outEncoded->SpeedHorizontal = encodeSpeedHorizontal(inData->SpeedHorizontal, &bitflag);
    outEncoded->SpeedMult = bitflag;
    outEncoded->SpeedVertical = encodeSpeedVertical(inData->SpeedVertical);
    outEncoded->Latitude = encodeLatLon(inData->Latitude);
    outEncoded->Longitude = encodeLatLon(inData->Longitude);
    outEncoded->AltitudeBaro = encodeAltitude(inData->AltitudeBaro);
    outEncoded->AltitudeGeo = encodeAltitude(inData->AltitudeGeo);
    outEncoded->HeightType = inData->HeightType;
    outEncoded->Height = encodeAltitude(inData->Height);
    outEncoded->HorizAccuracy = inData->HorizAccuracy;
    outEncoded->VertAccuracy = inData->VertAccuracy;
    outEncoded->BaroAccuracy = inData->BaroAccuracy;
    outEncoded->SpeedAccuracy = inData->SpeedAccuracy;
    outEncoded->TSAccuracy = inData->TSAccuracy;
    outEncoded->Reserved2 = 0;
    outEncoded->TimeStamp = encodeTimeStamp(inData->TimeStamp);
    outEncoded->Reserved3 = 0;
    return ODID_SUCCESS;
}

/**
* Encode Auth message (packed, ready for broadcast)
*
* @param outEncoded Output (encoded/packed) structure
* @param inData     Input data (non encoded/packed) structure
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int encodeAuthMessage(ODID_Auth_encoded *outEncoded, ODID_Auth_data *inData)
{
    if (!outEncoded || !inData || !intInRange(inData->AuthType, 0, 15))
        return ODID_FAIL;

    if (inData->DataPage >= ODID_AUTH_MAX_PAGES)
        return ODID_FAIL;

    if (inData->DataPage == 0) {
        if (inData->LastPageIndex >= ODID_AUTH_MAX_PAGES)
            return ODID_FAIL;

#if (MAX_AUTH_LENGTH < UINT8_MAX)
        if (inData->Length > MAX_AUTH_LENGTH)
            return ODID_FAIL;
#endif

        int len = ODID_AUTH_PAGE_ZERO_DATA_SIZE +
                  inData->LastPageIndex * ODID_AUTH_PAGE_NONZERO_DATA_SIZE;
        if (len < inData->Length)
            return ODID_FAIL;
    }

    outEncoded->page_zero.MessageType = ODID_MESSAGETYPE_AUTH;
    outEncoded->page_zero.ProtoVersion = ODID_PROTOCOL_VERSION;
    outEncoded->page_zero.AuthType = inData->AuthType;
    outEncoded->page_zero.DataPage = inData->DataPage;

    if (inData->DataPage == 0) {
        outEncoded->page_zero.LastPageIndex = inData->LastPageIndex;
        outEncoded->page_zero.Length = inData->Length;
        outEncoded->page_zero.Timestamp = inData->Timestamp;
        memcpy(outEncoded->page_zero.AuthData, inData->AuthData,
               sizeof(outEncoded->page_zero.AuthData));
    } else {
        memcpy(outEncoded->page_non_zero.AuthData, inData->AuthData,
               sizeof(outEncoded->page_non_zero.AuthData));
    }
    return ODID_SUCCESS;
}

/**
* Encode Self ID message (packed, ready for broadcast)
*
* @param outEncoded Output (encoded/packed) structure
* @param inData     Input data (non encoded/packed) structure
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int encodeSelfIDMessage(ODID_SelfID_encoded *outEncoded, ODID_SelfID_data *inData)
{
    if (!outEncoded || !inData || !intInRange(inData->DescType, 0, 255))
        return ODID_FAIL;

    outEncoded->MessageType = ODID_MESSAGETYPE_SELF_ID;
    outEncoded->ProtoVersion = ODID_PROTOCOL_VERSION;
    outEncoded->DescType = inData->DescType;
    strncpy(outEncoded->Desc, inData->Desc, sizeof(outEncoded->Desc));
    return ODID_SUCCESS;
}

/**
* Encode System message (packed, ready for broadcast)
*
* @param outEncoded Output (encoded/packed) structure
* @param inData     Input data (non encoded/packed) structure
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int encodeSystemMessage(ODID_System_encoded *outEncoded, ODID_System_data *inData)
{
    if (!outEncoded || !inData ||
        !intInRange(inData->OperatorLocationType, 0, 3) ||
        !intInRange(inData->ClassificationType, 0, 7) ||
        !intInRange(inData->CategoryEU, 0, 15) ||
        !intInRange(inData->ClassEU, 0, 15))
        return ODID_FAIL;

    if (inData->OperatorLatitude < MIN_LAT || inData->OperatorLatitude > MAX_LAT ||
        inData->OperatorLongitude < MIN_LON || inData->OperatorLongitude > MAX_LON)
        return ODID_FAIL;

    if (inData->AreaRadius > MAX_AREA_RADIUS)
        return ODID_FAIL;

    if (inData->AreaCeiling < MIN_ALT || inData->AreaCeiling > MAX_ALT ||
        inData->AreaFloor < MIN_ALT || inData->AreaFloor > MAX_ALT ||
        inData->OperatorAltitudeGeo < MIN_ALT || inData->OperatorAltitudeGeo > MAX_ALT)
        return ODID_FAIL;

    outEncoded->MessageType = ODID_MESSAGETYPE_SYSTEM;
    outEncoded->ProtoVersion = ODID_PROTOCOL_VERSION;
    outEncoded->Reserved = 0;
    outEncoded->OperatorLocationType = inData->OperatorLocationType;
    outEncoded->ClassificationType = inData->ClassificationType;
    outEncoded->OperatorLatitude = encodeLatLon(inData->OperatorLatitude);
    outEncoded->OperatorLongitude = encodeLatLon(inData->OperatorLongitude);
    outEncoded->AreaCount = inData->AreaCount;
    outEncoded->AreaRadius = encodeAreaRadius(inData->AreaRadius);
    outEncoded->AreaCeiling = encodeAltitude(inData->AreaCeiling);
    outEncoded->AreaFloor = encodeAltitude(inData->AreaFloor);
    outEncoded->CategoryEU = inData->CategoryEU;
    outEncoded->ClassEU = inData->ClassEU;
    outEncoded->OperatorAltitudeGeo = encodeAltitude(inData->OperatorAltitudeGeo);
    outEncoded->Timestamp = inData->Timestamp;
    outEncoded->Reserved2 = 0;
    return ODID_SUCCESS;
}

/**
* Encode Operator ID message (packed, ready for broadcast)
*
* @param outEncoded Output (encoded/packed) structure
* @param inData     Input data (non encoded/packed) structure
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int encodeOperatorIDMessage(ODID_OperatorID_encoded *outEncoded, ODID_OperatorID_data *inData)
{
    if (!outEncoded || !inData || !intInRange(inData->OperatorIdType, 0, 255))
        return ODID_FAIL;

    outEncoded->MessageType = ODID_MESSAGETYPE_OPERATOR_ID;
    outEncoded->ProtoVersion = ODID_PROTOCOL_VERSION;
    outEncoded->OperatorIdType = inData->OperatorIdType;
    strncpy(outEncoded->OperatorId, inData->OperatorId, sizeof(outEncoded->OperatorId));
    memset(outEncoded->Reserved, 0, sizeof(outEncoded->Reserved));
    return ODID_SUCCESS;
}

/**
* Check whether the data fields of a pack structure are valid
*
* @param msgs   Pointer to the buffer containing the messages
* @param amount The amount of messages in the pack
* @return       ODID_SUCCESS or ODID_FAIL;
*/
static int checkPackContent(ODID_Message_encoded *msgs, int amount)
{
    if (amount <= 0 || amount > ODID_PACK_MAX_MESSAGES)
        return ODID_FAIL;

    int numMessages[6] = { 0 }; // Counters for relevant parts of ODID_messagetype_t
    for (int i = 0; i < amount; i++) {
        uint8_t MessageType = decodeMessageType(msgs[i].rawData[0]);

        // Check for illegal content. This also avoids recursive calls between
        // decodeOpenDroneID() and decodeMessagePack()/checkPackContent()
        if (MessageType <= ODID_MESSAGETYPE_OPERATOR_ID)
            numMessages[MessageType]++;
        else
            return ODID_FAIL;
    }

    // Allow max one of each message except Basic ID and Authorization.
    if (numMessages[ODID_MESSAGETYPE_BASIC_ID] > ODID_BASIC_ID_MAX_MESSAGES ||
        numMessages[ODID_MESSAGETYPE_LOCATION] > 1 ||
        numMessages[ODID_MESSAGETYPE_AUTH] > ODID_AUTH_MAX_PAGES ||
        numMessages[ODID_MESSAGETYPE_SELF_ID] > 1 ||
        numMessages[ODID_MESSAGETYPE_SYSTEM] > 1 ||
        numMessages[ODID_MESSAGETYPE_OPERATOR_ID] > 1)
        return ODID_FAIL;

    return ODID_SUCCESS;
}

/**
* Encode message pack. I.e. a collection of multiple encoded messages
*
* @param outEncoded Output (encoded/packed) structure
* @param inData     Input data (non encoded/packed) structure
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int encodeMessagePack(ODID_MessagePack_encoded *outEncoded, ODID_MessagePack_data *inData)
{
    if (!outEncoded || !inData || inData->SingleMessageSize != ODID_MESSAGE_SIZE)
        return ODID_FAIL;

    if (checkPackContent(inData->Messages, inData->MsgPackSize) != ODID_SUCCESS)
        return ODID_FAIL;

    outEncoded->MessageType = ODID_MESSAGETYPE_PACKED;
    outEncoded->ProtoVersion = ODID_PROTOCOL_VERSION;

    outEncoded->SingleMessageSize = inData->SingleMessageSize;
    outEncoded->MsgPackSize = inData->MsgPackSize;

    for (int i = 0; i < inData->MsgPackSize; i++)
        memcpy(&outEncoded->Messages[i], &inData->Messages[i], ODID_MESSAGE_SIZE);

    return ODID_SUCCESS;
}

/**
* Dencode direction from Open Drone ID packed message
*
* @param Direction_enc encoded direction
* @param EWDirection East/West direction flag
* @return direction in degrees (0 - 359)
*/
static float decodeDirection(uint8_t Direction_enc, uint8_t EWDirection)
{
    if (EWDirection)
        return (float) Direction_enc + 180;
    else
        return (float) Direction_enc;
}

/**
* Dencode speed from Open Drone ID packed message
*
* @param Speed_enc encoded speed
* @param mult multiplier flag
* @return decoded speed in m/s
*/
static float decodeSpeedHorizontal(uint8_t Speed_enc, uint8_t mult)
{
    if (mult)
        return ((float) Speed_enc * SPEED_DIV[1]) + (UINT8_MAX * SPEED_DIV[0]);
    else
        return (float) Speed_enc * SPEED_DIV[0];
}

/**
* Decode Vertical Speed from Open Drone ID Packed Message
*
* @param SpeedVertical_enc Encoded Vertical Speed
* @return decoded Vertical Speed in m/s
*/
static float decodeSpeedVertical(int8_t SpeedVertical_enc)
{
    return (float) SpeedVertical_enc * VSPEED_DIV;
}

/**
* Decode Latitude or Longitude value into a signed Integer ODID format
*
* @param LatLon_enc Either Lat or Lon ecoded int value
* @return decoded (double) Lat or Lon
*/
static double decodeLatLon(int32_t LatLon_enc)
{
    return (double) LatLon_enc / LATLON_MULT;
}

/**
* Decode Altitude from ODID packed format
*
* @param Alt_enc Encoded Altitude to decode
* @return decoded Altitude (in meters)
*/
static float decodeAltitude(uint16_t Alt_enc)
{
    return (float) Alt_enc * ALT_DIV - (float) ALT_ADDER;
}

/**
* Decode timestamp data from ODID packed format
*
* @param Seconds_enc Encoded Timestamp
* @return Decoded timestamp (seconds since the hour)
*/
static float decodeTimeStamp(uint16_t Seconds_enc)
{
    if (Seconds_enc == INV_TIMESTAMP)
        return INV_TIMESTAMP;
    else
        return (float) Seconds_enc / 10;
}

/**
* Decode area radius data from ODID format
*
* This decodes a 1 byte value to the area radius in meters
*
* @param Radius_enc Encoded area radius
* @return The radius of the drone area/swarm in meters
*/
static uint16_t decodeAreaRadius(uint8_t Radius_enc)
{
    return (uint16_t) ((int) Radius_enc * 10);
}

/**
* Get the ID type of the basic ID message
*
* @param inEncoded  Input message (encoded/packed) structure
* @param idType     Output: The ID type of this basic ID message
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int getBasicIDType(ODID_BasicID_encoded *inEncoded, enum ODID_idtype *idType)
{
    if (!inEncoded || !idType || inEncoded->MessageType != ODID_MESSAGETYPE_BASIC_ID)
        return ODID_FAIL;

    *idType = (enum ODID_idtype) inEncoded->IDType;
    return ODID_SUCCESS;
}

/**
* Decode Basic ID data from packed message
*
* @param outData   Output: decoded message
* @param inEncoded Input message (encoded/packed) structure
* @return          ODID_SUCCESS or ODID_FAIL;
*/
int decodeBasicIDMessage(ODID_BasicID_data *outData, ODID_BasicID_encoded *inEncoded)
{
    if (!outData || !inEncoded ||
        inEncoded->MessageType != ODID_MESSAGETYPE_BASIC_ID ||
        !intInRange(inEncoded->IDType, 0, 15) ||
        !intInRange(inEncoded->UAType, 0, 15))
        return ODID_FAIL;

    outData->IDType = (ODID_idtype_t) inEncoded->IDType;
    outData->UAType = (ODID_uatype_t) inEncoded->UAType;
    safe_dec_copyfill(outData->UASID, inEncoded->UASID, sizeof(outData->UASID));
    return ODID_SUCCESS;
}

/**
* Decode Location data from packed message
*
* @param outData   Output: decoded message
* @param inEncoded Input message (encoded/packed) structure
* @return          ODID_SUCCESS or ODID_FAIL;
*/
int decodeLocationMessage(ODID_Location_data *outData, ODID_Location_encoded *inEncoded)
{
    if (!outData || !inEncoded ||
        inEncoded->MessageType != ODID_MESSAGETYPE_LOCATION ||
        !intInRange(inEncoded->Status, 0, 15))
        return ODID_FAIL;

    outData->Status = (ODID_status_t) inEncoded->Status;
    outData->Direction = decodeDirection(inEncoded->Direction, inEncoded-> EWDirection);
    outData->SpeedHorizontal = decodeSpeedHorizontal(inEncoded->SpeedHorizontal, inEncoded->SpeedMult);
    outData->SpeedVertical = decodeSpeedVertical(inEncoded->SpeedVertical);
    outData->Latitude = decodeLatLon(inEncoded->Latitude);
    outData->Longitude = decodeLatLon(inEncoded->Longitude);
    outData->AltitudeBaro = decodeAltitude(inEncoded->AltitudeBaro);
    outData->AltitudeGeo = decodeAltitude(inEncoded->AltitudeGeo);
    outData->HeightType = (ODID_Height_reference_t) inEncoded->HeightType;
    outData->Height = decodeAltitude(inEncoded->Height);
    outData->HorizAccuracy = (ODID_Horizontal_accuracy_t) inEncoded->HorizAccuracy;
    outData->VertAccuracy = (ODID_Vertical_accuracy_t) inEncoded->VertAccuracy;
    outData->BaroAccuracy = (ODID_Vertical_accuracy_t) inEncoded->BaroAccuracy;
    outData->SpeedAccuracy = (ODID_Speed_accuracy_t) inEncoded->SpeedAccuracy;
    outData->TSAccuracy = (ODID_Timestamp_accuracy_t) inEncoded->TSAccuracy;
    outData->TimeStamp = decodeTimeStamp(inEncoded->TimeStamp);
    return ODID_SUCCESS;
}

/**
* Get the page number of the authorization message
*
* @param inEncoded  Input message (encoded/packed) structure
* @param pageNum    Output: The page number of this authorization message
* @return           ODID_SUCCESS or ODID_FAIL;
*/
int getAuthPageNum(ODID_Auth_encoded *inEncoded, int *pageNum)
{
    if (!inEncoded || !pageNum ||
        inEncoded->page_zero.MessageType != ODID_MESSAGETYPE_AUTH ||
        !intInRange(inEncoded->page_zero.AuthType, 0, 15) ||
        !intInRange(inEncoded->page_zero.DataPage, 0, ODID_AUTH_MAX_PAGES - 1))
        return ODID_FAIL;

    *pageNum = inEncoded->page_zero.DataPage;
    return ODID_SUCCESS;
}

/**
* Decode Auth data from packed message
*
* @param outData   Output: decoded message
* @param inEncoded Input message (encoded/packed) structure
* @return          ODID_SUCCESS or ODID_FAIL;
*/
int decodeAuthMessage(ODID_Auth_data *outData, ODID_Auth_encoded *inEncoded)
{
    if (!outData || !inEncoded ||
        inEncoded->page_zero.MessageType != ODID_MESSAGETYPE_AUTH ||
        !intInRange(inEncoded->page_zero.AuthType, 0, 15) ||
        !intInRange(inEncoded->page_zero.DataPage, 0, ODID_AUTH_MAX_PAGES - 1))
        return ODID_FAIL;

    if (inEncoded->page_zero.DataPage == 0) {
        if (inEncoded->page_zero.LastPageIndex >= ODID_AUTH_MAX_PAGES)
            return ODID_FAIL;

#if (MAX_AUTH_LENGTH < UINT8_MAX)
        if (inEncoded->page_zero.Length > MAX_AUTH_LENGTH)
            return ODID_FAIL;
#endif

        int len = ODID_AUTH_PAGE_ZERO_DATA_SIZE +
                  inEncoded->page_zero.LastPageIndex * ODID_AUTH_PAGE_NONZERO_DATA_SIZE;
        if (len < inEncoded->page_zero.Length)
            return ODID_FAIL;
    }

    outData->AuthType = (ODID_authtype_t) inEncoded->page_zero.AuthType;
    outData->DataPage = inEncoded->page_zero.DataPage;
    if (inEncoded->page_zero.DataPage == 0) {
        outData->LastPageIndex = inEncoded->page_zero.LastPageIndex;
        outData->Length = inEncoded->page_zero.Length;
        outData->Timestamp = inEncoded->page_zero.Timestamp;
        memset(outData->AuthData, 0, sizeof(outData->AuthData));
        memcpy(outData->AuthData, inEncoded->page_zero.AuthData,
               ODID_AUTH_PAGE_ZERO_DATA_SIZE);
    } else {
        memset(outData->AuthData, 0, sizeof(outData->AuthData));
        memcpy(outData->AuthData, inEncoded->page_non_zero.AuthData,
               ODID_AUTH_PAGE_NONZERO_DATA_SIZE);
    }

    return ODID_SUCCESS;
}

/**
* Decode Self ID data from packed message
*
* @param outData   Output: decoded message
* @param inEncoded Input message (encoded/packed) structure
* @return          ODID_SUCCESS or ODID_FAIL;
*/
int decodeSelfIDMessage(ODID_SelfID_data *outData, ODID_SelfID_encoded *inEncoded)
{
    if (!outData || !inEncoded ||
        inEncoded->MessageType != ODID_MESSAGETYPE_SELF_ID)
        return ODID_FAIL;

    outData->DescType = (ODID_desctype_t) inEncoded->DescType;
    safe_dec_copyfill(outData->Desc, inEncoded->Desc, sizeof(outData->Desc));
    return ODID_SUCCESS;
}

/**
* Decode System data from packed message
*
* @param outData   Output: decoded message
* @param inEncoded Input message (encoded/packed) structure
* @return          ODID_SUCCESS or ODID_FAIL;
*/
int decodeSystemMessage(ODID_System_data *outData, ODID_System_encoded *inEncoded)
{
    if (!outData || !inEncoded ||
        inEncoded->MessageType != ODID_MESSAGETYPE_SYSTEM)
        return ODID_FAIL;

    outData->OperatorLocationType =
        (ODID_operator_location_type_t) inEncoded->OperatorLocationType;
    outData->ClassificationType =
        (ODID_classification_type_t) inEncoded->ClassificationType;
    outData->OperatorLatitude = decodeLatLon(inEncoded->OperatorLatitude);
    outData->OperatorLongitude = decodeLatLon(inEncoded->OperatorLongitude);
    outData->AreaCount = inEncoded->AreaCount;
    outData->AreaRadius = decodeAreaRadius(inEncoded->AreaRadius);
    outData->AreaCeiling = decodeAltitude(inEncoded->AreaCeiling);
    outData->AreaFloor = decodeAltitude(inEncoded->AreaFloor);
    outData->CategoryEU = (ODID_category_EU_t) inEncoded->CategoryEU;
    outData->ClassEU = (ODID_class_EU_t) inEncoded->ClassEU;
    outData->OperatorAltitudeGeo = decodeAltitude(inEncoded->OperatorAltitudeGeo);
    outData->Timestamp = inEncoded->Timestamp;
    return ODID_SUCCESS;
}

/**
* Decode Operator ID data from packed message
*
* @param outData   Output: decoded message
* @param inEncoded Input message (encoded/packed) structure
* @return          ODID_SUCCESS or ODID_FAIL;
*/
int decodeOperatorIDMessage(ODID_OperatorID_data *outData, ODID_OperatorID_encoded *inEncoded)
{
    if (!outData || !inEncoded ||
        inEncoded->MessageType != ODID_MESSAGETYPE_OPERATOR_ID)
        return ODID_FAIL;

    outData->OperatorIdType = (ODID_operatorIdType_t) inEncoded->OperatorIdType;
    safe_dec_copyfill(outData->OperatorId, inEncoded->OperatorId, sizeof(outData->OperatorId));
    return ODID_SUCCESS;
}

/**
* Decode Message Pack from packed message
*
* The various Valid flags in uasData are set true whenever a message has been
* decoded and the corresponding data structure has been filled. The caller must
* clear these flags before calling decodeMessagePack().
*
* @param uasData Output: Structure containing buffers for all message data
* @param pack    Pointer to an encoded packed message
* @return        ODID_SUCCESS or ODID_FAIL;
*/
int decodeMessagePack(ODID_UAS_Data *uasData, ODID_MessagePack_encoded *pack)
{
    if (!uasData || !pack || pack->MessageType != ODID_MESSAGETYPE_PACKED)
        return ODID_FAIL;

    if (pack->SingleMessageSize != ODID_MESSAGE_SIZE)
        return ODID_FAIL;

    if (checkPackContent(pack->Messages, pack->MsgPackSize) != ODID_SUCCESS)
        return ODID_FAIL;

    for (int i = 0; i < pack->MsgPackSize; i++) {
        decodeOpenDroneID(uasData, pack->Messages[i].rawData);
    }
    return ODID_SUCCESS;
}

/**
* Decodes the message type of a packed Open Drone ID message
*
* @param byte   The first byte of the message
* @return       The message type: ODID_messagetype_t
*/
ODID_messagetype_t decodeMessageType(uint8_t byte)
{
    switch (byte >> 4)
    {
    case ODID_MESSAGETYPE_BASIC_ID:
        return ODID_MESSAGETYPE_BASIC_ID;
    case ODID_MESSAGETYPE_LOCATION:
        return ODID_MESSAGETYPE_LOCATION;
    case ODID_MESSAGETYPE_AUTH:
        return ODID_MESSAGETYPE_AUTH;
    case ODID_MESSAGETYPE_SELF_ID:
        return ODID_MESSAGETYPE_SELF_ID;
    case ODID_MESSAGETYPE_SYSTEM:
        return ODID_MESSAGETYPE_SYSTEM;
    case ODID_MESSAGETYPE_OPERATOR_ID:
        return ODID_MESSAGETYPE_OPERATOR_ID;
    case ODID_MESSAGETYPE_PACKED:
        return ODID_MESSAGETYPE_PACKED;
    default:
        return ODID_MESSAGETYPE_INVALID;
    }
}

/**
* Parse encoded Open Drone ID data to identify the message type. Then decode
* from Open Drone ID packed format into the appropriate Open Drone ID structure
*
* This function assumes that msgData points to a buffer containing all
* ODID_MESSAGE_SIZE bytes of an Open Drone ID message.
*
* The various Valid flags in uasData are set true whenever a message has been
* decoded and the corresponding data structure has been filled. The caller must
* clear these flags before calling decodeOpenDroneID().
*
* @param uasData    Structure containing buffers for all message data
* @param msgData    Pointer to a buffer containing a full encoded Open Drone ID
*                   message
* @return           The message type: ODID_messagetype_t
*/
ODID_messagetype_t decodeOpenDroneID(ODID_UAS_Data *uasData, uint8_t *msgData)
{
    if (!uasData || !msgData)
        return ODID_MESSAGETYPE_INVALID;

    switch (decodeMessageType(msgData[0]))
    {
    case ODID_MESSAGETYPE_BASIC_ID: {
        ODID_BasicID_encoded *basicId = (ODID_BasicID_encoded *) msgData;
        enum ODID_idtype idType;
        if (getBasicIDType(basicId, &idType) == ODID_SUCCESS) {
            // Find a free slot to store the current message in or overwrite old data of the same type.
            for (int i = 0; i < ODID_BASIC_ID_MAX_MESSAGES; i++) {
                enum ODID_idtype storedType = uasData->BasicID[i].IDType;
                if (storedType == ODID_IDTYPE_NONE || storedType == idType) {
                    if (decodeBasicIDMessage(&uasData->BasicID[i], basicId) == ODID_SUCCESS) {
                        uasData->BasicIDValid[i] = 1;
                        return ODID_MESSAGETYPE_BASIC_ID;
                    }
                }
            }
        }
        break;
    }
    case ODID_MESSAGETYPE_LOCATION: {
        ODID_Location_encoded *location = (ODID_Location_encoded *) msgData;
        if (decodeLocationMessage(&uasData->Location, location) == ODID_SUCCESS) {
            uasData->LocationValid = 1;
            return ODID_MESSAGETYPE_LOCATION;
        }
        break;
    }
    case ODID_MESSAGETYPE_AUTH: {
        ODID_Auth_encoded *auth = (ODID_Auth_encoded *) msgData;
        int pageNum;
        if (getAuthPageNum(auth, &pageNum) == ODID_SUCCESS) {
            ODID_Auth_data *authData = &uasData->Auth[pageNum];
            if (decodeAuthMessage(authData, auth) == ODID_SUCCESS) {
                uasData->AuthValid[pageNum] = 1;
                return ODID_MESSAGETYPE_AUTH;
            }
        }
        break;
    }
    case ODID_MESSAGETYPE_SELF_ID: {
        ODID_SelfID_encoded *selfId = (ODID_SelfID_encoded *) msgData;
        if (decodeSelfIDMessage(&uasData->SelfID, selfId) == ODID_SUCCESS) {
            uasData->SelfIDValid = 1;
            return ODID_MESSAGETYPE_SELF_ID;
        }
        break;
    }
    case ODID_MESSAGETYPE_SYSTEM: {
        ODID_System_encoded *system = (ODID_System_encoded *) msgData;
        if (decodeSystemMessage(&uasData->System, system) == ODID_SUCCESS) {
            uasData->SystemValid = 1;
            return ODID_MESSAGETYPE_SYSTEM;
        }
        break;
    }
    case ODID_MESSAGETYPE_OPERATOR_ID: {
        ODID_OperatorID_encoded *operatorId = (ODID_OperatorID_encoded *) msgData;
        if (decodeOperatorIDMessage(&uasData->OperatorID, operatorId) == ODID_SUCCESS) {
            uasData->OperatorIDValid = 1;
            return ODID_MESSAGETYPE_OPERATOR_ID;
        }
        break;
    }
    case ODID_MESSAGETYPE_PACKED: {
        ODID_MessagePack_encoded *pack = (ODID_MessagePack_encoded *) msgData;
        if (decodeMessagePack(uasData, pack) == ODID_SUCCESS)
            return ODID_MESSAGETYPE_PACKED;
        break;
    }
    default:
        break;
    }

    return ODID_MESSAGETYPE_INVALID;
}

/**
* Safely fill then copy string to destination (when decoding)
*
* This prevents overrun and guarantees copy behavior (fully null padded)
* This function was specially made because the encoded data may not be null
* terminated (if full size).
* Therefore, the destination must use the last byte for a null (and is +1 in size)
*
* @param dstStr Destination string
* @param srcStr Source string
* @param dstSize Destination size
*/
static char *safe_dec_copyfill(char *dstStr, const char *srcStr, int dstSize)
{
    memset(dstStr, 0, dstSize);  // fills destination with nulls
    strncpy(dstStr, srcStr, dstSize-1); // copy only up to dst size-1 (no overruns)
    return dstStr;
}

/**
* Safely range check a value and return the minimum or max within the range if exceeded
*
* @param inValue Value to range-check
* @param startRange Start of range to compare
* @param endRange End of range to compare
* @return same value if it fits, otherwise, min or max of range as appropriate.
*/
static int intRangeMax(int64_t inValue, int startRange, int endRange) {
    if ( inValue < startRange ) {
        return startRange;
    } else if (inValue > endRange) {
        return endRange;
    } else {
        return (int) inValue;
    }
}

/**
 * Determine if an Int is in range
 *
 * @param inValue Value to range-check
 * @param startRange Start of range to compare
 * @param endRange End of range to compare
 * @return 1 = yes, 0 = no
 */
static int intInRange(int inValue, int startRange, int endRange)
{
    if (inValue < startRange || inValue > endRange) {
        return 0;
    } else {
        return 1;
    }
}

/**
* This converts a horizontal accuracy float value to the corresponding enum
*
* @param Accuracy The horizontal accuracy in meters
* @return Enum value representing the accuracy
*/
ODID_Horizontal_accuracy_t createEnumHorizontalAccuracy(float Accuracy)
{
    if (Accuracy >= 18520)
        return ODID_HOR_ACC_UNKNOWN;
    else if (Accuracy >= 7408)
        return ODID_HOR_ACC_10NM;
    else if (Accuracy >= 3704)
        return ODID_HOR_ACC_4NM;
    else if (Accuracy >= 1852)
        return ODID_HOR_ACC_2NM;
    else if (Accuracy >= 926)
        return ODID_HOR_ACC_1NM;
    else if (Accuracy >= 555.6f)
        return ODID_HOR_ACC_0_5NM;
    else if (Accuracy >= 185.2f)
        return ODID_HOR_ACC_0_3NM;
    else if (Accuracy >= 92.6f)
        return ODID_HOR_ACC_0_1NM;
    else if (Accuracy >= 30)
        return ODID_HOR_ACC_0_05NM;
    else if (Accuracy >= 10)
        return ODID_HOR_ACC_30_METER;
    else if (Accuracy >= 3)
        return ODID_HOR_ACC_10_METER;
    else if (Accuracy >= 1)
        return ODID_HOR_ACC_3_METER;
    else if (Accuracy > 0)
        return ODID_HOR_ACC_1_METER;
    else
        return ODID_HOR_ACC_UNKNOWN;
}

/**
* This converts a vertical accuracy float value to the corresponding enum
*
* @param Accuracy The vertical accuracy in meters
* @return Enum value representing the accuracy
*/
ODID_Vertical_accuracy_t createEnumVerticalAccuracy(float Accuracy)
{
    if (Accuracy >= 150)
        return ODID_VER_ACC_UNKNOWN;
    else if (Accuracy >= 45)
        return ODID_VER_ACC_150_METER;
    else if (Accuracy >= 25)
        return ODID_VER_ACC_45_METER;
    else if (Accuracy >= 10)
        return ODID_VER_ACC_25_METER;
    else if (Accuracy >= 3)
        return ODID_VER_ACC_10_METER;
    else if (Accuracy >= 1)
        return ODID_VER_ACC_3_METER;
    else if (Accuracy > 0)
        return ODID_VER_ACC_1_METER;
    else
        return ODID_VER_ACC_UNKNOWN;
}

/**
* This converts a speed accuracy float value to the corresponding enum
*
* @param Accuracy The speed accuracy in m/s
* @return Enum value representing the accuracy
*/
ODID_Speed_accuracy_t createEnumSpeedAccuracy(float Accuracy)
{
    if (Accuracy >= 10)
        return ODID_SPEED_ACC_UNKNOWN;
    else if (Accuracy >= 3)
        return ODID_SPEED_ACC_10_METERS_PER_SECOND;
    else if (Accuracy >= 1)
        return ODID_SPEED_ACC_3_METERS_PER_SECOND;
    else if (Accuracy >= 0.3f)
        return ODID_SPEED_ACC_1_METERS_PER_SECOND;
    else if (Accuracy > 0)
        return ODID_SPEED_ACC_0_3_METERS_PER_SECOND;
    else
        return ODID_SPEED_ACC_UNKNOWN;
}

/**
* This converts a timestamp accuracy float value to the corresponding enum
*
* @param Accuracy The timestamp accuracy in seconds
* @return Enum value representing the accuracy
*/
ODID_Timestamp_accuracy_t createEnumTimestampAccuracy(float Accuracy)
{
    if (Accuracy > 1.5f)
        return ODID_TIME_ACC_UNKNOWN;
    else if (Accuracy > 1.4f)
        return ODID_TIME_ACC_1_5_SECOND;
    else if (Accuracy > 1.3f)
        return ODID_TIME_ACC_1_4_SECOND;
    else if (Accuracy > 1.2f)
        return ODID_TIME_ACC_1_3_SECOND;
    else if (Accuracy > 1.1f)
        return ODID_TIME_ACC_1_2_SECOND;
    else if (Accuracy > 1.0f)
        return ODID_TIME_ACC_1_1_SECOND;
    else if (Accuracy > 0.9f)
        return ODID_TIME_ACC_1_0_SECOND;
    else if (Accuracy > 0.8f)
        return ODID_TIME_ACC_0_9_SECOND;
    else if (Accuracy > 0.7f)
        return ODID_TIME_ACC_0_8_SECOND;
    else if (Accuracy > 0.6f)
        return ODID_TIME_ACC_0_7_SECOND;
    else if (Accuracy > 0.5f)
        return ODID_TIME_ACC_0_6_SECOND;
    else if (Accuracy > 0.4f)
        return ODID_TIME_ACC_0_5_SECOND;
    else if (Accuracy > 0.3f)
        return ODID_TIME_ACC_0_4_SECOND;
    else if (Accuracy > 0.2f)
        return ODID_TIME_ACC_0_3_SECOND;
    else if (Accuracy > 0.1f)
        return ODID_TIME_ACC_0_2_SECOND;
    else if (Accuracy > 0.0f)
        return ODID_TIME_ACC_0_1_SECOND;
    else
        return ODID_TIME_ACC_UNKNOWN;
}

/**
* This decodes a horizontal accuracy enum to the corresponding float value
*
* @param Accuracy Enum value representing the accuracy
* @return The maximum horizontal accuracy in meters
*/
float decodeHorizontalAccuracy(ODID_Horizontal_accuracy_t Accuracy)
{
    switch (Accuracy)
    {
    case ODID_HOR_ACC_UNKNOWN:
        return 18520;
    case ODID_HOR_ACC_10NM:
        return 18520;
    case ODID_HOR_ACC_4NM:
        return 7808;
    case ODID_HOR_ACC_2NM:
        return 3704;
    case ODID_HOR_ACC_1NM:
        return 1852;
    case ODID_HOR_ACC_0_5NM:
        return 926;
    case ODID_HOR_ACC_0_3NM:
        return 555.6f;
    case ODID_HOR_ACC_0_1NM:
        return 185.2f;
    case ODID_HOR_ACC_0_05NM:
        return 92.6f;
    case ODID_HOR_ACC_30_METER:
        return 30;
    case ODID_HOR_ACC_10_METER:
        return 10;
    case ODID_HOR_ACC_3_METER:
        return 3;
    case ODID_HOR_ACC_1_METER:
        return 1;
    default:
        return 18520;
    }
}

/**
* This decodes a vertical accuracy enum to the corresponding float value
*
* @param Accuracy Enum value representing the accuracy
* @return The maximum vertical accuracy in meters
*/
float decodeVerticalAccuracy(ODID_Vertical_accuracy_t Accuracy)
{
    switch (Accuracy)
    {
    case ODID_VER_ACC_UNKNOWN:
        return 150;
    case ODID_VER_ACC_150_METER:
        return 150;
    case ODID_VER_ACC_45_METER:
        return 45;
    case ODID_VER_ACC_25_METER:
        return 25;
    case ODID_VER_ACC_10_METER:
        return 10;
    case ODID_VER_ACC_3_METER:
        return 3;
    case ODID_VER_ACC_1_METER:
        return 1;
    default:
        return 150;
    }
}

/**
* This decodes a speed accuracy enum to the corresponding float value
*
* @param Accuracy Enum value representing the accuracy
* @return The maximum speed accuracy in m/s
*/
float decodeSpeedAccuracy(ODID_Speed_accuracy_t Accuracy)
{
    switch (Accuracy)
    {
    case ODID_SPEED_ACC_UNKNOWN:
        return 10;
    case ODID_SPEED_ACC_10_METERS_PER_SECOND:
        return 10;
    case ODID_SPEED_ACC_3_METERS_PER_SECOND:
        return 3;
    case ODID_SPEED_ACC_1_METERS_PER_SECOND:
        return 1;
    case ODID_SPEED_ACC_0_3_METERS_PER_SECOND:
        return 0.3f;
    default:
        return 10;
    }
}

/**
* This decodes a timestamp accuracy enum to the corresponding float value
*
* @param Accuracy Enum value representing the accuracy
* @return The maximum timestamp accuracy in seconds
*/
float decodeTimestampAccuracy(ODID_Timestamp_accuracy_t Accuracy)
{
    switch (Accuracy)
    {
    case ODID_TIME_ACC_UNKNOWN:
        return 0.0f;
    case ODID_TIME_ACC_0_1_SECOND:
        return 0.1f;
    case ODID_TIME_ACC_0_2_SECOND:
        return 0.2f;
    case ODID_TIME_ACC_0_3_SECOND:
        return 0.3f;
    case ODID_TIME_ACC_0_4_SECOND:
        return 0.4f;
    case ODID_TIME_ACC_0_5_SECOND:
        return 0.5f;
    case ODID_TIME_ACC_0_6_SECOND:
        return 0.6f;
    case ODID_TIME_ACC_0_7_SECOND:
        return 0.7f;
    case ODID_TIME_ACC_0_8_SECOND:
        return 0.8f;
    case ODID_TIME_ACC_0_9_SECOND:
        return 0.9f;
    case ODID_TIME_ACC_1_0_SECOND:
        return 1.0f;
    case ODID_TIME_ACC_1_1_SECOND:
        return 1.1f;
    case ODID_TIME_ACC_1_2_SECOND:
        return 1.2f;
    case ODID_TIME_ACC_1_3_SECOND:
        return 1.3f;
    case ODID_TIME_ACC_1_4_SECOND:
        return 1.4f;
    case ODID_TIME_ACC_1_5_SECOND:
        return 1.5f;
    default:
        return 0.0f;
    }
}

#ifndef ODID_DISABLE_PRINTF

/**
* Print array of bytes as a hex string
*
* @param byteArray Array of bytes to be printed
* @param asize Size of array of bytes to be printed
*/

void printByteArray(uint8_t *byteArray, uint16_t asize, int spaced)
{
    if (ENABLE_DEBUG) {
        int x;
        for (x=0;x<asize;x++) {
            printf("%02x", (unsigned int) byteArray[x]);
            if (spaced) {
                printf(" ");
            }
        }
        printf("\n");
    }
}

/**
* Print formatted BasicID Data
*
* @param BasicID structure to be printed
*/
void printBasicID_data(ODID_BasicID_data *BasicID)
{
    // Ensure the ID is null-terminated
    char buf[ODID_ID_SIZE + 1] = { 0 };
    memcpy(buf, BasicID->UASID, ODID_ID_SIZE);

    const char ODID_BasicID_data_format[] =
        "UAType: %d\nIDType: %d\nUASID: %s\n";
    printf(ODID_BasicID_data_format, BasicID->IDType, BasicID->UAType, buf);
}

/**
* Print formatted Location Data
*
* @param Location structure to be printed
*/
void printLocation_data(ODID_Location_data *Location)
{
    const char ODID_Location_data_format[] =
        "Status: %d\nDirection: %.1f\nSpeedHori: %.2f\nSpeedVert: "\
        "%.2f\nLat/Lon: %.7f, %.7f\nAlt: Baro, Geo, Height above %s: %.2f, "\
        "%.2f, %.2f\nHoriz, Vert, Baro, Speed, TS Accuracy: %.1f, %.1f, %.1f, "\
        "%.1f, %.1f\nTimeStamp: %.2f\n";
    printf(ODID_Location_data_format, Location->Status,
        (double) Location->Direction, (double) Location->SpeedHorizontal,
        (double) Location->SpeedVertical, Location->Latitude,
        Location->Longitude, Location->HeightType ? "Ground" : "TakeOff",
        (double) Location->AltitudeBaro, (double) Location->AltitudeGeo,
        (double) Location->Height,
        (double) decodeHorizontalAccuracy(Location->HorizAccuracy),
        (double) decodeVerticalAccuracy(Location->VertAccuracy),
        (double) decodeVerticalAccuracy(Location->BaroAccuracy),
        (double) decodeSpeedAccuracy(Location->SpeedAccuracy),
        (double) decodeTimestampAccuracy(Location->TSAccuracy),
        (double) Location->TimeStamp);
}

/**
* Print formatted Auth Data
*
* @param Auth structure to be printed
*/
void printAuth_data(ODID_Auth_data *Auth)
{
    if (Auth->DataPage == 0) {
        const char ODID_Auth_data_format[] =
            "AuthType: %d\nDataPage: %d\nLastPageIndex: %d\nLength: %d\n"\
            "Timestamp: %u\nAuthData: ";
        printf(ODID_Auth_data_format, Auth->AuthType, Auth->DataPage,
               Auth->LastPageIndex, Auth->Length, Auth->Timestamp);
        for (int i = 0; i < ODID_AUTH_PAGE_ZERO_DATA_SIZE; i++)
            printf("0x%02X ", Auth->AuthData[i]);
    } else {
        const char ODID_Auth_data_format[] =
            "AuthType: %d\nDataPage: %d\nAuthData: ";
        printf(ODID_Auth_data_format, Auth->AuthType, Auth->DataPage);
        for (int i = 0; i < ODID_AUTH_PAGE_NONZERO_DATA_SIZE; i++)
            printf("0x%02X ", Auth->AuthData[i]);
    }
    printf("\n");
}

/**
* Print formatted SelfID Data
*
* @param SelfID structure to be printed
*/
void printSelfID_data(ODID_SelfID_data *SelfID)
{
    // Ensure the description is null-terminated
    char buf[ODID_STR_SIZE + 1] = { 0 };
    memcpy(buf, SelfID->Desc, ODID_STR_SIZE);

    const char ODID_SelfID_data_format[] = "DescType: %d\nDesc: %s\n";
    printf(ODID_SelfID_data_format, SelfID->DescType, buf);
}

/**
* Print formatted System Data
*
* @param System_data structure to be printed
*/
void printSystem_data(ODID_System_data *System_data)
{
    const char ODID_System_data_format[] = "Operator Location Type: %d\n"
        "Classification Type: %d\nLat/Lon: %.7f, %.7f\n"
        "Area Count, Radius, Ceiling, Floor: %d, %d, %.2f, %.2f\n"
        "Category EU: %d, Class EU: %d, Altitude: %.2f, Timestamp: %u\n";
    printf(ODID_System_data_format, System_data->OperatorLocationType,
        System_data->ClassificationType,
        System_data->OperatorLatitude, System_data->OperatorLongitude,
        System_data->AreaCount, System_data->AreaRadius,
        (double) System_data->AreaCeiling, (double) System_data->AreaFloor,
        System_data->CategoryEU, System_data->ClassEU,
        (double) System_data->OperatorAltitudeGeo, System_data->Timestamp);
}

/**
* Print formatted OperatorID Data
*
* @param OperatorID structure to be printed
*/
void printOperatorID_data(ODID_OperatorID_data *operatorID)
{
    // Ensure the ID is null-terminated
    char buf[ODID_ID_SIZE + 1] = { 0 };
    memcpy(buf, operatorID->OperatorId, ODID_ID_SIZE);

    const char ODID_OperatorID_data_format[] =
        "OperatorIdType: %d\nOperatorId: %s\n";
    printf(ODID_OperatorID_data_format, operatorID->OperatorIdType, buf);
}

#endif // ODID_DISABLE_PRINTF

/*
 * MAVLink and DJI DroneID decoding
 *
 * Additions to the Open Drone ID C Library, not part of upstream
 * opendroneid-core-c. Both decoders convert what they receive to ASTM F3411
 * messages and pass those to decodeOpenDroneID(). Data from MAVLink, from DJI
 * DroneID and from ASTM Remote ID is therefore stored in the same
 * ODID_UAS_Data, after the same range checks.
 */

// Both MAVLink and DJI DroneID transmit numbers in little endian byte order
static uint16_t getLe16(const uint8_t *data)
{
    return (uint16_t) (data[0] | (data[1] << 8));
}

static uint32_t getLe32(const uint8_t *data)
{
    return (uint32_t) data[0] | ((uint32_t) data[1] << 8) |
           ((uint32_t) data[2] << 16) | ((uint32_t) data[3] << 24);
}

static float getLeFloat(const uint8_t *data)
{
    uint32_t raw = getLe32(data);
    float value;
    memcpy(&value, &raw, sizeof(value));
    return value;
}

#define MAV2_STX          0xFD // First byte of a MAVLink 2 frame
#define MAV2_HEADER_SIZE  10
#define MAV2_CRC_SIZE     2
#define MAV2_IFLAG_SIGNED 0x01 // Incompatibility flag: a signature follows the checksum

// The MAVLink messages that are decoded, with the CRC_EXTRA value of their
// definition and the position of their id_or_mac field in the payload
static const struct {
    uint32_t msgId;
    uint8_t crcExtra;
    uint8_t idOrMacOffset;
} mavlinkMessages[] = {
    { ODID_MAVLINK_MSG_ID_BASIC_ID,       114, 2 },
    { ODID_MAVLINK_MSG_ID_LOCATION,       254, 32 },
    { ODID_MAVLINK_MSG_ID_AUTHENTICATION, 140, 6 },
    { ODID_MAVLINK_MSG_ID_SELF_ID,        249, 2 },
    { ODID_MAVLINK_MSG_ID_SYSTEM,         77,  30 },
    { ODID_MAVLINK_MSG_ID_OPERATOR_ID,    49,  2 },
    { ODID_MAVLINK_MSG_ID_MESSAGE_PACK,   94,  2 },
};

/**
* Add one byte to the checksum of a MAVLink frame (CRC-16/MCRF4XX)
*
* @param crc  The checksum so far. 0xFFFF at the start
* @param data The byte to add
* @return     The new checksum
*/
static uint16_t mavlinkCrc(uint16_t crc, uint8_t data)
{
    uint8_t tmp = (uint8_t) (data ^ (crc & 0xFF));
    tmp = (uint8_t) (tmp ^ (tmp << 4));
    return (uint16_t) ((crc >> 8) ^ (tmp << 8) ^ (tmp << 3) ^ (tmp >> 4));
}

/**
* Initialize the working data of parseMavlinkByte()
*
* @param parser Working data of one MAVLink stream
*/
void odid_initMavlinkParser(ODID_Mavlink_parser *parser)
{
    if (!parser)
        return;
    memset(parser, 0, sizeof(ODID_Mavlink_parser));
}

/**
* Decode the payload of a MAVLink Open Drone ID message
*
* The data of the MAVLink message is encoded to the corresponding Open Drone
* ID message, which is then decoded with decodeOpenDroneID(). A MAVLink message
* with a value that the Open Drone ID message cannot hold is discarded.
*
* MAVLink transmits the fields of a message sorted by the size of their type.
* The positions in the payload are therefore not in the order of the message
* definition.
*
* The various Valid flags in uasData are set true whenever a message has been
* decoded and the corresponding data structure has been filled. The caller must
* clear these flags before calling decodeMavlinkMessage().
*
* @param uasData    Structure containing buffers for all message data
* @param msgId      Id of the MAVLink message
* @param payload    Payload of the MAVLink message as it was received
* @param payloadLen Number of bytes in payload
* @return           The message type: ODID_messagetype_t
*/
ODID_messagetype_t decodeMavlinkMessage(ODID_UAS_Data *uasData, uint32_t msgId,
                                        const uint8_t *payload, uint8_t payloadLen)
{
    if (!uasData || !payload)
        return ODID_MESSAGETYPE_INVALID;

    // MAVLink 2 does not transmit the zero bytes at the end of a payload
    uint8_t msg[ODID_MAVLINK_MAX_PAYLOAD_SIZE];
    memset(msg, 0, sizeof(msg));
    memcpy(msg, payload, payloadLen);

    ODID_Message_encoded encoded;

    switch (msgId)
    {
    case ODID_MAVLINK_MSG_ID_BASIC_ID: {
        // target_system 0, target_component 1, id_or_mac 2, id_type 22,
        // ua_type 23, uas_id 24
        ODID_BasicID_data basicId;
        odid_initBasicIDData(&basicId);
        basicId.IDType = (ODID_idtype_t) msg[22];
        basicId.UAType = (ODID_uatype_t) msg[23];
        memcpy(basicId.UASID, &msg[24], ODID_ID_SIZE);
        if (encodeBasicIDMessage(&encoded.basicId, &basicId) != ODID_SUCCESS)
            return ODID_MESSAGETYPE_INVALID;
        break;
    }
    case ODID_MAVLINK_MSG_ID_LOCATION: {
        // latitude 0, longitude 4, altitude_barometric 8, altitude_geodetic 12,
        // height 16, timestamp 20, direction 24, speed_horizontal 26,
        // speed_vertical 28, target_system 30, target_component 31,
        // id_or_mac 32, status 52, height_reference 53, horizontal_accuracy 54,
        // vertical_accuracy 55, barometer_accuracy 56, speed_accuracy 57,
        // timestamp_accuracy 58
        ODID_Location_data location;
        odid_initLocationData(&location);
        location.Latitude = (double) (int32_t) getLe32(&msg[0]) / 1E7;
        location.Longitude = (double) (int32_t) getLe32(&msg[4]) / 1E7;
        location.AltitudeBaro = getLeFloat(&msg[8]);
        location.AltitudeGeo = getLeFloat(&msg[12]);
        location.Height = getLeFloat(&msg[16]);
        location.TimeStamp = getLeFloat(&msg[20]);
        location.Direction = (float) getLe16(&msg[24]) / 100;
        location.SpeedHorizontal = (float) getLe16(&msg[26]) / 100;
        location.SpeedVertical = (float) (int16_t) getLe16(&msg[28]) / 100;
        location.Status = (ODID_status_t) msg[52];
        location.HeightType = (ODID_Height_reference_t) msg[53];
        location.HorizAccuracy = (ODID_Horizontal_accuracy_t) msg[54];
        location.VertAccuracy = (ODID_Vertical_accuracy_t) msg[55];
        location.BaroAccuracy = (ODID_Vertical_accuracy_t) msg[56];
        location.SpeedAccuracy = (ODID_Speed_accuracy_t) msg[57];
        location.TSAccuracy = (ODID_Timestamp_accuracy_t) msg[58];
        // The range checks of the encoder do not catch NaN
        if (isnan(location.AltitudeBaro) || isnan(location.AltitudeGeo) ||
            isnan(location.Height) || isnan(location.TimeStamp))
            return ODID_MESSAGETYPE_INVALID;
        if (encodeLocationMessage(&encoded.location, &location) != ODID_SUCCESS)
            return ODID_MESSAGETYPE_INVALID;
        break;
    }
    case ODID_MAVLINK_MSG_ID_AUTHENTICATION: {
        // timestamp 0, target_system 4, target_component 5, id_or_mac 6,
        // authentication_type 26, data_page 27, last_page_index 28, length 29,
        // authentication_data 30
        ODID_Auth_data auth;
        odid_initAuthData(&auth);
        auth.AuthType = (ODID_authtype_t) msg[26];
        auth.DataPage = msg[27];
        if (auth.DataPage == 0) {
            auth.LastPageIndex = msg[28];
            auth.Length = msg[29];
            auth.Timestamp = getLe32(&msg[0]);
            memcpy(auth.AuthData, &msg[30], ODID_AUTH_PAGE_ZERO_DATA_SIZE);
        } else {
            memcpy(auth.AuthData, &msg[30], ODID_AUTH_PAGE_NONZERO_DATA_SIZE);
        }
        if (encodeAuthMessage(&encoded.auth, &auth) != ODID_SUCCESS)
            return ODID_MESSAGETYPE_INVALID;
        break;
    }
    case ODID_MAVLINK_MSG_ID_SELF_ID: {
        // target_system 0, target_component 1, id_or_mac 2,
        // description_type 22, description 23
        ODID_SelfID_data selfId;
        odid_initSelfIDData(&selfId);
        selfId.DescType = (ODID_desctype_t) msg[22];
        memcpy(selfId.Desc, &msg[23], ODID_STR_SIZE);
        if (encodeSelfIDMessage(&encoded.selfId, &selfId) != ODID_SUCCESS)
            return ODID_MESSAGETYPE_INVALID;
        break;
    }
    case ODID_MAVLINK_MSG_ID_SYSTEM: {
        // operator_latitude 0, operator_longitude 4, area_ceiling 8,
        // area_floor 12, operator_altitude_geo 16, timestamp 20, area_count 24,
        // area_radius 26, target_system 28, target_component 29, id_or_mac 30,
        // operator_location_type 50, classification_type 51, category_eu 52,
        // class_eu 53
        ODID_System_data system;
        odid_initSystemData(&system);
        system.OperatorLatitude = (double) (int32_t) getLe32(&msg[0]) / 1E7;
        system.OperatorLongitude = (double) (int32_t) getLe32(&msg[4]) / 1E7;
        system.AreaCeiling = getLeFloat(&msg[8]);
        system.AreaFloor = getLeFloat(&msg[12]);
        system.OperatorAltitudeGeo = getLeFloat(&msg[16]);
        system.Timestamp = getLe32(&msg[20]);
        system.AreaCount = getLe16(&msg[24]);
        system.AreaRadius = getLe16(&msg[26]);
        system.OperatorLocationType = (ODID_operator_location_type_t) msg[50];
        system.ClassificationType = (ODID_classification_type_t) msg[51];
        system.CategoryEU = (ODID_category_EU_t) msg[52];
        system.ClassEU = (ODID_class_EU_t) msg[53];
        // The range checks of the encoder do not catch NaN
        if (isnan(system.AreaCeiling) || isnan(system.AreaFloor) ||
            isnan(system.OperatorAltitudeGeo))
            return ODID_MESSAGETYPE_INVALID;
        if (encodeSystemMessage(&encoded.system, &system) != ODID_SUCCESS)
            return ODID_MESSAGETYPE_INVALID;
        break;
    }
    case ODID_MAVLINK_MSG_ID_OPERATOR_ID: {
        // target_system 0, target_component 1, id_or_mac 2,
        // operator_id_type 22, operator_id 23
        ODID_OperatorID_data operatorId;
        odid_initOperatorIDData(&operatorId);
        operatorId.OperatorIdType = (ODID_operatorIdType_t) msg[22];
        memcpy(operatorId.OperatorId, &msg[23], ODID_ID_SIZE);
        if (encodeOperatorIDMessage(&encoded.operatorId, &operatorId) != ODID_SUCCESS)
            return ODID_MESSAGETYPE_INVALID;
        break;
    }
    case ODID_MAVLINK_MSG_ID_MESSAGE_PACK: {
        // target_system 0, target_component 1, id_or_mac 2,
        // single_message_size 22, msg_pack_size 23, messages 24
        // The messages are already encoded Open Drone ID messages
        ODID_MessagePack_encoded pack;
        uint8_t packSize = msg[23];
        if (msg[22] != ODID_MESSAGE_SIZE ||
            packSize < 1 || packSize > ODID_PACK_MAX_MESSAGES)
            return ODID_MESSAGETYPE_INVALID;
        memset(&pack, 0, sizeof(pack));
        pack.MessageType = ODID_MESSAGETYPE_PACKED;
        pack.ProtoVersion = ODID_PROTOCOL_VERSION;
        pack.SingleMessageSize = ODID_MESSAGE_SIZE;
        pack.MsgPackSize = packSize;
        memcpy(pack.Messages, &msg[24], (size_t) packSize * ODID_MESSAGE_SIZE);
        return decodeOpenDroneID(uasData, (uint8_t *) &pack);
    }
    default:
        return ODID_MESSAGETYPE_INVALID;
    }

    return decodeOpenDroneID(uasData, encoded.rawData);
}

/**
* Parse incoming data for detecting MAVLink Open Drone ID messages
*
* This function must be called for each byte of data received.
*
* When the bytes from subsequent calls form a MAVLink 2 frame with a correct
* checksum that holds an Open Drone ID message, the message is decoded with
* decodeMavlinkMessage(). All other data is skipped. This includes MAVLink 1
* frames, since those cannot hold these messages.
*
* A start byte is not proof of a frame. It can be a data byte of another
* frame. When the bytes that follow a start byte turn out not to be an Open
* Drone ID frame, the search continues with the byte after that start byte, so
* that a frame that begins within those bytes is not missed.
*
* At most one message is decoded per call. Messages that were held up behind
* such a start byte are decoded one by one in the calls that follow.
*
* @param parser  Working data of this MAVLink stream
* @param uasData Structure containing buffers for all message data
* @param data    One byte of data to be parsed
* @return        The type of message decoded
*/
ODID_messagetype_t parseMavlinkByte(ODID_Mavlink_parser *parser, ODID_UAS_Data *uasData,
                                    uint8_t data)
{
    if (!parser || !uasData)
        return ODID_MESSAGETYPE_INVALID;

    if (parser->len >= sizeof(parser->buf))
        parser->len = 0;
    parser->buf[parser->len++] = data;

    for (;;) {
        uint8_t *buf = parser->buf;

        // A frame begins with the start byte. Remove what is in front of it
        uint16_t start = 0;
        while (start < parser->len && buf[start] != MAV2_STX)
            start++;
        parser->len = (uint16_t) (parser->len - start);
        memmove(buf, buf + start, parser->len);

        if (parser->len < MAV2_HEADER_SIZE)
            break; // Wait for the rest of the header

        // Header: start byte 0, payload length 1, incompatibility flags 2,
        // compatibility flags 3, sequence 4, system ID 5, component ID 6,
        // message id 7 (3 bytes)
        uint8_t payloadLen = buf[1];
        uint32_t msgId = (uint32_t) buf[7] | ((uint32_t) buf[8] << 8) |
                         ((uint32_t) buf[9] << 16);
        uint16_t frameLen = (uint16_t) (MAV2_HEADER_SIZE + payloadLen + MAV2_CRC_SIZE);

        int entry = -1;
        for (int i = 0; i < (int) (sizeof(mavlinkMessages) / sizeof(mavlinkMessages[0])); i++) {
            if (mavlinkMessages[i].msgId == msgId)
                entry = i;
        }

        int valid = 0;
        // A frame with an incompatibility flag that is not known must be dropped
        if (entry >= 0 && (buf[2] & ~MAV2_IFLAG_SIGNED) == 0) {
            if (parser->len < frameLen)
                break; // Wait for the rest of the frame

            // The checksum covers the frame without its start byte, followed
            // by the CRC_EXTRA value of the message
            uint16_t crc = 0xFFFF;
            for (int i = 1; i < frameLen - MAV2_CRC_SIZE; i++)
                crc = mavlinkCrc(crc, buf[i]);
            crc = mavlinkCrc(crc, mavlinkMessages[entry].crcExtra);
            valid = (crc == getLe16(&buf[frameLen - MAV2_CRC_SIZE]));
        }

        if (!valid) {
            // Not an Open Drone ID frame. Search on behind this start byte
            parser->len--;
            memmove(buf, buf + 1, parser->len);
            continue;
        }

        ODID_messagetype_t type = decodeMavlinkMessage(uasData, msgId,
                                                       &buf[MAV2_HEADER_SIZE], payloadLen);
        if (type != ODID_MESSAGETYPE_INVALID) {
            parser->sysId = buf[5];
            parser->compId = buf[6];
            memset(parser->idOrMac, 0, sizeof(parser->idOrMac));
            for (int i = 0; i < ODID_ID_SIZE; i++) {
                int pos = mavlinkMessages[entry].idOrMacOffset + i;
                if (pos < payloadLen)
                    parser->idOrMac[i] = buf[MAV2_HEADER_SIZE + pos];
            }
        }

        parser->len = (uint16_t) (parser->len - frameLen);
        memmove(buf, buf + frameLen, parser->len);

        // What is left in buf is examined when the next byte arrives
        if (type != ODID_MESSAGETYPE_INVALID)
            return type;
    }

    return ODID_MESSAGETYPE_INVALID;
}

#define DJI_IE_HEADER_SIZE        9    // Element ID, length, OUI (3 bytes), vendor type,
                                       // 2 bytes of unknown use, record type
#define DJI_RECORD_FLIGHT_INFO    0x10
#define DJI_RECORD_FLIGHT_PURPOSE 0x11
#define DJI_SERIAL_SIZE           16

/**
* Decode a latitude or longitude of DJI DroneID
*
* @param LatLon_enc Lat or Lon in units of 1E-7 radians
* @return           decoded (double) Lat or Lon in degrees
*/
static double decodeDJILatLon(int32_t LatLon_enc)
{
    return (double) LatLon_enc * (57.29577951308232 / 1E7);
}

/**
* Store the serial number of a DJI DroneID record as a Basic ID message
*
* A serial number that is empty or not printable text is not stored.
*
* @param uasData Structure containing buffers for all message data
* @param serial  The DJI_SERIAL_SIZE bytes of the serial number
*/
static void decodeDJISerial(ODID_UAS_Data *uasData, const uint8_t *serial)
{
    ODID_BasicID_data basicId;
    ODID_Message_encoded encoded;

    odid_initBasicIDData(&basicId);
    basicId.IDType = ODID_IDTYPE_SERIAL_NUMBER;
    for (int i = 0; i < DJI_SERIAL_SIZE && serial[i]; i++) {
        if (serial[i] < 0x20 || serial[i] > 0x7E)
            return;
        basicId.UASID[i] = (char) serial[i];
    }

    if (basicId.UASID[0] &&
        encodeBasicIDMessage(&encoded.basicId, &basicId) == ODID_SUCCESS)
        decodeOpenDroneID(uasData, encoded.rawData);
}

/**
* Store a position of a DJI DroneID record as the operator location of a
* System message
*
* @param uasData Structure containing buffers for all message data
* @param lat     Latitude in units of 1E-7 radians
* @param lon     Longitude in units of 1E-7 radians
* @param type    What the position is
* @return        ODID_SUCCESS or ODID_FAIL. Lat and Lon 0 is not a position
*/
static int decodeDJIOperatorLocation(ODID_UAS_Data *uasData, int32_t lat, int32_t lon,
                                     ODID_operator_location_type_t type)
{
    ODID_System_data system;
    ODID_Message_encoded encoded;

    if (lat == 0 && lon == 0)
        return ODID_FAIL;

    odid_initSystemData(&system);
    system.OperatorLocationType = type;
    system.OperatorLatitude = decodeDJILatLon(lat);
    system.OperatorLongitude = decodeDJILatLon(lon);

    if (encodeSystemMessage(&encoded.system, &system) != ODID_SUCCESS ||
        decodeOpenDroneID(uasData, encoded.rawData) != ODID_MESSAGETYPE_SYSTEM)
        return ODID_FAIL;
    return ODID_SUCCESS;
}

/**
* Decode the flight info record of DJI DroneID
*
* The record starts the same way in all versions:
*   0  version (1 byte)
*   1  sequence number (2 bytes)
*   3  state flags (2 bytes)
*   5  serial number (16 bytes)
*  21  longitude (4 bytes)
*  25  latitude (4 bytes)
*  29  altitude, height, velocity north, east and up (2 bytes each)
* Version 1 continues with:
*  39  pitch, roll, yaw (2 bytes each)
*  45  home longitude (4 bytes)
*  49  home latitude (4 bytes)
*  53  product type (1 byte), UUID length (1 byte), UUID (20 bytes)
* Version 2 continues with:
*  39  yaw (2 bytes)
*  41  time (8 bytes)
*  49  pilot latitude (4 bytes)
*  53  pilot longitude (4 bytes)
*  57  home longitude (4 bytes)
*  61  home latitude (4 bytes)
*  65  product type (1 byte), UUID length (1 byte), UUID (20 bytes)
* A record of another version is decoded up to the latitude.
*
* @param uasData Structure containing buffers for all message data
* @param record  The record, starting with its version byte
* @param len     Number of bytes in record
* @return        ODID_SUCCESS or ODID_FAIL;
*/
static int decodeDJIFlightInfo(ODID_UAS_Data *uasData, const uint8_t *record, size_t len)
{
    // The part up to the latitude is the same in all versions
    if (len < 29)
        return ODID_FAIL;

    decodeDJISerial(uasData, &record[5]);

    int32_t lon = (int32_t) getLe32(&record[21]);
    int32_t lat = (int32_t) getLe32(&record[25]);
    if (lat != 0 || lon != 0) {
        ODID_Location_data location;
        ODID_Message_encoded encoded;

        odid_initLocationData(&location);
        location.Latitude = decodeDJILatLon(lat);
        location.Longitude = decodeDJILatLon(lon);
        location.TimeStamp = INV_TIMESTAMP;
        if (encodeLocationMessage(&encoded.location, &location) == ODID_SUCCESS)
            decodeOpenDroneID(uasData, encoded.rawData);
    }

    uint8_t version = record[0];
    if (version == 1 && len >= 53) {
        decodeDJIOperatorLocation(uasData, (int32_t) getLe32(&record[49]),
                                  (int32_t) getLe32(&record[45]),
                                  ODID_OPERATOR_LOCATION_TYPE_TAKEOFF);
    } else if (version == 2 && len >= 65) {
        if (decodeDJIOperatorLocation(uasData, (int32_t) getLe32(&record[49]),
                                      (int32_t) getLe32(&record[53]),
                                      ODID_OPERATOR_LOCATION_TYPE_LIVE_GNSS) != ODID_SUCCESS)
            decodeDJIOperatorLocation(uasData, (int32_t) getLe32(&record[61]),
                                      (int32_t) getLe32(&record[57]),
                                      ODID_OPERATOR_LOCATION_TYPE_TAKEOFF);
    }

    return ODID_SUCCESS;
}

/**
* Decode the flight purpose record of DJI DroneID
*
*   0   serial number (16 bytes)
*  16   length of the drone ID (1 byte)
*  17   drone ID entered by the pilot (10 bytes)
*  27   length of the flight purpose (1 byte)
*  28   flight purpose entered by the pilot (up to 100 bytes)
*
* @param uasData Structure containing buffers for all message data
* @param record  The record, starting with the serial number
* @param len     Number of bytes in record
* @return        ODID_SUCCESS or ODID_FAIL;
*/
static int decodeDJIFlightPurpose(ODID_UAS_Data *uasData, const uint8_t *record, size_t len)
{
    ODID_SelfID_data selfId;
    ODID_Message_encoded encoded;

    if (len < 28)
        return ODID_FAIL;

    decodeDJISerial(uasData, record);

    // The text can be shorter than its length field says
    size_t purposeLen = record[27];
    if (purposeLen > len - 28)
        purposeLen = len - 28;
    if (purposeLen > ODID_STR_SIZE)
        purposeLen = ODID_STR_SIZE;

    odid_initSelfIDData(&selfId);
    selfId.DescType = ODID_DESC_TYPE_TEXT;
    memcpy(selfId.Desc, &record[28], purposeLen);

    if (selfId.Desc[0] &&
        encodeSelfIDMessage(&encoded.selfId, &selfId) == ODID_SUCCESS)
        decodeOpenDroneID(uasData, encoded.rawData);

    return ODID_SUCCESS;
}

/**
* Decode a DJI DroneID information element of a Wi-Fi beacon frame
*
* The data of the element is encoded to the corresponding Open Drone ID
* messages, which are then decoded with decodeOpenDroneID(). See the
* description in opendroneid.h for the fields that are converted.
*
* The various Valid flags in uasData are set true whenever a message has been
* decoded and the corresponding data structure has been filled. The caller must
* clear these flags before calling decodeDJIDroneID().
*
* @param uasData Structure containing buffers for all message data
* @param ie      Pointer to a vendor specific information element, starting at
*                the element ID
* @param ieLen   Number of bytes from ie to the end of the frame
* @return        ODID_SUCCESS or ODID_FAIL;
*/
int decodeDJIDroneID(ODID_UAS_Data *uasData, const uint8_t *ie, size_t ieLen)
{
    static const uint8_t djiOui[3] = { 0x26, 0x37, 0x12 };

    if (!uasData || !ie || ieLen < DJI_IE_HEADER_SIZE)
        return ODID_FAIL;

    // Element ID 0, length of what follows 1, OUI 2, vendor type 5,
    // 2 bytes of unknown use 6, record type 8, record 9
    size_t end = (size_t) ie[1] + 2;
    if (ie[0] != 0xDD || end < DJI_IE_HEADER_SIZE || end > ieLen ||
        memcmp(&ie[2], djiOui, sizeof(djiOui)) != 0)
        return ODID_FAIL;

    const uint8_t *record = &ie[DJI_IE_HEADER_SIZE];
    size_t recordLen = end - DJI_IE_HEADER_SIZE;

    switch (ie[8])
    {
    case DJI_RECORD_FLIGHT_INFO:
        return decodeDJIFlightInfo(uasData, record, recordLen);
    case DJI_RECORD_FLIGHT_PURPOSE:
        return decodeDJIFlightPurpose(uasData, record, recordLen);
    default:
        return ODID_FAIL;
    }
}
