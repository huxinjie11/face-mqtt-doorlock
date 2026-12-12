#ifndef __ONENET_DM_H__
#define __ONENET_DM_H__

#include "cJSON.h"

/**
 * @brief 物模型数据初始化
 * @param 无
 * @return 无
 */
void onenet_dm_init(void);

/**
 * @brief 处理物模型下行的数据 平台->设备
 * @param property_js 属性JSON对象
 * @return 无
 */
void onenet_property_handle(cJSON* property_js);

/**
 * @brief 上传物模型数据到平台 设备->平台
 * @param 无
 * @return 属性JSON对象
 */
cJSON* onenet_property_upload_dm(void);

#endif //   __ONENET_DM_H__