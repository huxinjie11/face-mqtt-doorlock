/**
 * Copyright (c), 2012~2024 iot.10086.cn All Rights Reserved
 *
 * @file dev_token.c
 * @brief Generate token for mqtt and coap protocol
 * @note  已移植到 ESP-IDF: wolfSSL -> mbedTLS, osl_* -> 标准C函数
 */

/*****************************************************************************/
/* Includes                                                                  */
/*****************************************************************************/
#include "dev_token.h"

#include <stdio.h>
#include <string.h>

#include "mbedtls/base64.h"
#include "mbedtls/md.h"

/*****************************************************************************/
/* Local Definitions ( Constant and Macro )                                  */
/*****************************************************************************/
#define DEV_TOKEN_LEN 256
#define DEV_TOKEN_VERISON_STR "2018-10-31"

#define DEV_TOKEN_SIG_METHOD_MD5 "md5"
#define DEV_TOKEN_SIG_METHOD_SHA1 "sha1"
#define DEV_TOKEN_SIG_METHOD_SHA256 "sha256"
#define DEV_TOKEN_SIG_METHOD_SM2 "sm2"

/*****************************************************************************/
/* Function Implementation                                                   */
/*****************************************************************************/
int32_t dev_token_generate(uint8_t* token, enum sig_method_e method, uint32_t exp_time, const uint8_t* product_id, const uint8_t* dev_name, const uint8_t* access_key)
{
    uint8_t  base64_data[128] = { 0 };      /* 存放base64解码后的key, 以及后续存放base64编码结果 */
    uint8_t  str_for_sig[256] = { 0 };      /* 签名原文 */
    uint8_t  sign_buf[128]    = { 0 };      /* HMAC原始结果 */
    size_t   base64_data_len  = sizeof(base64_data);
    const char* sig_method_str = NULL;
    size_t   sign_len         = 0;
    size_t   i                = 0;
    uint8_t* tmp              = NULL;
    mbedtls_md_type_t md_type = MBEDTLS_MD_SHA256;

    /*1. 拼接token前缀: version=2018-10-31 */
    snprintf((char*)token, DEV_TOKEN_LEN, "version=%s", DEV_TOKEN_VERISON_STR);

    /*2. 拼接资源路径: &res=products%2F{pid}%2Fdevices%2F{dev} */
    if (dev_name) {
        snprintf((char*)token + strlen((char*)token), DEV_TOKEN_LEN - strlen((char*)token),
                 "&res=products%%2F%s%%2Fdevices%%2F%s", product_id, dev_name);
    } else {
        snprintf((char*)token + strlen((char*)token), DEV_TOKEN_LEN - strlen((char*)token),
                 "&res=products%%2F%s", product_id);
    }

    /*3. 拼接过期时间: &et={exp_time} */
    snprintf((char*)token + strlen((char*)token), DEV_TOKEN_LEN - strlen((char*)token),
             "&et=%u", (unsigned int)exp_time);

    /*4. Base64解码access_key, 得到原始密钥 */
    mbedtls_base64_decode(base64_data, sizeof(base64_data), &base64_data_len,
                          access_key, strlen((const char*)access_key));

    /*5. 根据method选择哈希算法 */
    if (SIG_METHOD_MD5 == method) {
        md_type        = MBEDTLS_MD_MD5;
        sig_method_str = DEV_TOKEN_SIG_METHOD_MD5;
        sign_len       = 16;
    } else if (SIG_METHOD_SHA1 == method) {
        md_type        = MBEDTLS_MD_SHA1;
        sig_method_str = DEV_TOKEN_SIG_METHOD_SHA1;
        sign_len       = 20;
    } else if (SIG_METHOD_SHA256 == method) {
        md_type        = MBEDTLS_MD_SHA256;
        sig_method_str = DEV_TOKEN_SIG_METHOD_SHA256;
        sign_len       = 32;
    } else {
        /* SM2暂不支持, 回退到SHA256 */
        md_type        = MBEDTLS_MD_SHA256;
        sig_method_str = DEV_TOKEN_SIG_METHOD_SHA256;
        sign_len       = 32;
    }

    /*6. 拼接method: &method={method} */
    snprintf((char*)token + strlen((char*)token), DEV_TOKEN_LEN - strlen((char*)token),
             "&method=%s", sig_method_str);

    /*7. 拼接签名原文: et\nmethod\nres\nversion */
    if (dev_name) {
        snprintf((char*)str_for_sig, sizeof(str_for_sig), "%u\n%s\nproducts/%s/devices/%s\n%s",
                 (unsigned int)exp_time, sig_method_str, product_id, dev_name, DEV_TOKEN_VERISON_STR);
    } else {
        snprintf((char*)str_for_sig, sizeof(str_for_sig), "%u\n%s\nproducts/%s\n%s",
                 (unsigned int)exp_time, sig_method_str, product_id, DEV_TOKEN_VERISON_STR);
    }

    /*8. 计算HMAC */
    {
        const mbedtls_md_info_t* md = mbedtls_md_info_from_type(md_type);
        mbedtls_md_hmac(md, base64_data, base64_data_len,
                        str_for_sig, strlen((char*)str_for_sig), sign_buf);
    }

    /*9. 对HMAC结果做Base64编码 */
    memset(base64_data, 0, sizeof(base64_data));
    base64_data_len = sizeof(base64_data);
    mbedtls_base64_encode(base64_data, sizeof(base64_data), &base64_data_len,
                          sign_buf, sign_len);

    /*10. 拼接sign, 并对特殊字符做URL编码 */
    strcat((char*)token, "&sign=");
    tmp = token + strlen((char*)token);

    for (i = 0; i < base64_data_len; i++) {
        switch (base64_data[i]) {
            case '+':
                strcat((char*)tmp, "%2B");
                tmp += 3;
                break;
            case ' ':
                strcat((char*)tmp, "%20");
                tmp += 3;
                break;
            case '/':
                strcat((char*)tmp, "%2F");
                tmp += 3;
                break;
            case '?':
                strcat((char*)tmp, "%3F");
                tmp += 3;
                break;
            case '%':
                strcat((char*)tmp, "%25");
                tmp += 3;
                break;
            case '#':
                strcat((char*)tmp, "%23");
                tmp += 3;
                break;
            case '&':
                strcat((char*)tmp, "%26");
                tmp += 3;
                break;
            case '=':
                strcat((char*)tmp, "%3D");
                tmp += 3;
                break;
            default:
                *tmp = base64_data[i];
                tmp += 1;
                break;
        }
    }

    return 0;
}
