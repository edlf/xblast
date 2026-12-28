/*
 * BootHddKey.h
 *
 *  Created on: Sep 15, 2016
 *      Author: bennyboy
 */

#ifndef DRIVERS_IDE_BOOTHDDKEY_H_
#define DRIVERS_IDE_BOOTHDDKEY_H_

void         HMAC_hdd_calculation(int version, unsigned char *HMAC_result, ...);
unsigned int BootHddKeyGenerateEepromKeyData(unsigned char *pbEeprom_data, unsigned char *pbResult);
int          copy_swap_trim(unsigned char *dst, unsigned char *src, int len);
void         HMAC_SHA1(unsigned char *result,
                       unsigned char *key, int key_length,
                       unsigned char *text1, int text1_length,
                       unsigned char *text2, int text2_length);

#endif /* DRIVERS_IDE_BOOTHDDKEY_H_ */
