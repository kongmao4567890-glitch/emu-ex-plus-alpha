/* Bridge between NES.emu's iNES loader and the mapper boards ported from
 * FCEUmm (see mapinc.h). Only mapper numbers that NES.emu's own board table
 * doesn't handle are routed here, so existing mappers behave exactly as before. */
#include "mapinc.h"
#include "bridge.h"

namespace fceumm {

CartInfo iNESCart;

void BMC1024CA1_Init(CartInfo *info);
void BMC11160_Init(CartInfo *info);
void BMC12IN1_Init(CartInfo *info);
void BMC190in1_Init(CartInfo *info);
void BMC411120C_Init(CartInfo *info);
void BMC60311C_Init(CartInfo *info);
void BMC80013B_Init(CartInfo *info);
void BMC830118C_Init(CartInfo *info);
void BMC830134C_Init(CartInfo *info);
void BMC830425C4391T_Init(CartInfo *info);
void BMC891227_Init(CartInfo *info);
void BMC8IN1_Init(CartInfo *info);
void BMCBS5_Init(CartInfo *info);
void BMCCTC09_Init(CartInfo *info);
void BMCCTC12IN1_Init(CartInfo *info);
void BMCG146_Init(CartInfo *info);
void BMCGN26_Init(CartInfo *info);
void BMCK3006_Init(CartInfo *info);
void BMCK3033_Init(CartInfo *info);
void BMCK3046_Init(CartInfo *info);
void BMCL6IN1_Init(CartInfo *info);
void BMCNTD03_Init(CartInfo *info);
void BMCRESETTXROM_Init(CartInfo *info);
void BMCSA005A_Init(CartInfo *info);
void BTL900218_Init(CartInfo *info);
void DreamTech01_Init(CartInfo *info);
void FARIDSLROM8IN1_Init(CartInfo *info);
void FARIDUNROM_Init(CartInfo *info);
void J2282_Init(CartInfo *info);
void LH10_Init(CartInfo *info);
void LH51_Init(CartInfo *info);
void LH53_Init(CartInfo *info);
void MINDKIDS_Init(CartInfo *info);
void Mapper101_Init(CartInfo *info);
void Mapper104_Init(CartInfo *info);
void Mapper122_Init(CartInfo *info);
void Mapper128_Init(CartInfo *info);
void Mapper151_Init(CartInfo *info);
void Mapper158_Init(CartInfo *info);
void Mapper178_Init(CartInfo *info);
void Mapper182_Init(CartInfo *info);
void Mapper236_Init(CartInfo *info);
void Mapper237_Init(CartInfo *info);
void Mapper239_Init(CartInfo *info);
void Mapper264_Init(CartInfo *info);
void Mapper265_Init(CartInfo *info);
void Mapper267_Init(CartInfo *info);
void Mapper269_Init(CartInfo *info);
void Mapper270_Init(CartInfo *info);
void Mapper271_Init(CartInfo *info);
void Mapper272_Init(CartInfo *info);
void Mapper273_Init(CartInfo *info);
void Mapper277_Init(CartInfo *info);
void Mapper280_Init(CartInfo *info);
void Mapper281_Init(CartInfo *info);
void Mapper283_Init(CartInfo *info);
void Mapper285_Init(CartInfo *info);
void Mapper288_Init(CartInfo *info);
void Mapper291_Init(CartInfo *info);
void Mapper293_Init(CartInfo *info);
void Mapper294_Init(CartInfo *info);
void Mapper295_Init(CartInfo *info);
void Mapper297_Init(CartInfo *info);
void Mapper301_Init(CartInfo *info);
void Mapper310_Init(CartInfo *info);
void Mapper321_Init(CartInfo *info);
void Mapper326_Init(CartInfo *info);
void Mapper330_Init(CartInfo *info);
void Mapper334_Init(CartInfo *info);
void Mapper340_Init(CartInfo *info);
void Mapper341_Init(CartInfo *info);
void Mapper343_Init(CartInfo *info);
void Mapper351_Init(CartInfo *info);
void Mapper352_Init(CartInfo *info);
void Mapper353_Init(CartInfo *info);
void Mapper356_Init(CartInfo *info);
void Mapper357_Init(CartInfo *info);
void Mapper358_Init(CartInfo *info);
void Mapper359_Init(CartInfo *info);
void Mapper360_Init(CartInfo *info);
void Mapper362_Init(CartInfo *info);
void Mapper363_Init(CartInfo *info);
void Mapper364_Init(CartInfo *info);
void Mapper367_Init(CartInfo *info);
void Mapper368_Init(CartInfo *info);
void Mapper369_Init(CartInfo *info);
void Mapper372_Init(CartInfo *info);
void Mapper373_Init(CartInfo *info);
void Mapper374_Init(CartInfo *info);
void Mapper375_Init(CartInfo *info);
void Mapper376_Init(CartInfo *info);
void Mapper377_Init(CartInfo *info);
void Mapper378_Init(CartInfo *info);
void Mapper379_Init(CartInfo *info);
void Mapper381_Init(CartInfo *info);
void Mapper382_Init(CartInfo *info);
void Mapper383_Init(CartInfo *info);
void Mapper384_Init(CartInfo *info);
void Mapper385_Init(CartInfo *info);
void Mapper386_Init(CartInfo *info);
void Mapper387_Init(CartInfo *info);
void Mapper388_Init(CartInfo *info);
void Mapper389_Init(CartInfo *info);
void Mapper390_Init(CartInfo *info);
void Mapper391_Init(CartInfo *info);
void Mapper392_Init(CartInfo *info);
void Mapper393_Init(CartInfo *info);
void Mapper394_Init(CartInfo *info);
void Mapper395_Init(CartInfo *info);
void Mapper396_Init(CartInfo *info);
void Mapper397_Init(CartInfo *info);
void Mapper398_Init(CartInfo *info);
void Mapper399_Init(CartInfo *info);
void Mapper400_Init(CartInfo *info);
void Mapper401_Init(CartInfo *info);
void Mapper403_Init(CartInfo *info);
void Mapper404_Init(CartInfo *info);
void Mapper408_Init(CartInfo *info);
void Mapper409_Init(CartInfo *info);
void Mapper410_Init(CartInfo *info);
void Mapper412_Init(CartInfo *info);
void Mapper415_Init(CartInfo *info);
void Mapper416_Init(CartInfo *info);
void Mapper417_Init(CartInfo *info);
void Mapper418_Init(CartInfo *info);
void Mapper420_Init(CartInfo *info);
void Mapper421_Init(CartInfo *info);
void Mapper428_Init(CartInfo *info);
void Mapper429_Init(CartInfo *info);
void Mapper430_Init(CartInfo *info);
void Mapper431_Init(CartInfo *info);
void Mapper432_Init(CartInfo *info);
void Mapper433_Init(CartInfo *info);
void Mapper434_Init(CartInfo *info);
void Mapper435_Init(CartInfo *info);
void Mapper436_Init(CartInfo *info);
void Mapper437_Init(CartInfo *info);
void Mapper438_Init(CartInfo *info);
void Mapper439_Init(CartInfo *info);
void Mapper441_Init(CartInfo *info);
void Mapper443_Init(CartInfo *info);
void Mapper444_Init(CartInfo *info);
void Mapper445_Init(CartInfo *info);
void Mapper446_Init(CartInfo *info);
void Mapper447_Init(CartInfo *info);
void Mapper448_Init(CartInfo *info);
void Mapper449_Init(CartInfo *info);
void Mapper450_Init(CartInfo *info);
void Mapper453_Init(CartInfo *info);
void Mapper454_Init(CartInfo *info);
void Mapper455_Init(CartInfo *info);
void Mapper456_Init(CartInfo *info);
void Mapper457_Init(CartInfo *info);
void Mapper458_Init(CartInfo *info);
void Mapper459_Init(CartInfo *info);
void Mapper460_Init(CartInfo *info);
void Mapper461_Init(CartInfo *info);
void Mapper462_Init(CartInfo *info);
void Mapper463_Init(CartInfo *info);
void Mapper464_Init(CartInfo *info);
void Mapper465_Init(CartInfo *info);
void Mapper466_Init(CartInfo *info);
void Mapper467_Init(CartInfo *info);
void Mapper468_Init(CartInfo *info);
void Mapper472_Init(CartInfo *info);
void Mapper473_Init(CartInfo *info);
void Mapper474_Init(CartInfo *info);
void Mapper475_Init(CartInfo *info);
void Mapper476_Init(CartInfo *info);
void Mapper477_Init(CartInfo *info);
void Mapper478_Init(CartInfo *info);
void Mapper480_Init(CartInfo *info);
void Mapper481_Init(CartInfo *info);
void Mapper482_Init(CartInfo *info);
void Mapper483_Init(CartInfo *info);
void Mapper484_Init(CartInfo *info);
void Mapper485_Init(CartInfo *info);
void Mapper486_Init(CartInfo *info);
void Mapper487_Init(CartInfo *info);
void Mapper488_Init(CartInfo *info);
void Mapper489_Init(CartInfo *info);
void Mapper490_Init(CartInfo *info);
void Mapper491_Init(CartInfo *info);
void Mapper492_Init(CartInfo *info);
void Mapper493_Init(CartInfo *info);
void Mapper494_Init(CartInfo *info);
void Mapper495_Init(CartInfo *info);
void Mapper498_Init(CartInfo *info);
void Mapper499_Init(CartInfo *info);
void Mapper500_Init(CartInfo *info);
void Mapper501_Init(CartInfo *info);
void Mapper502_Init(CartInfo *info);
void Mapper503_Init(CartInfo *info);
void Mapper504_Init(CartInfo *info);
void Mapper505_Init(CartInfo *info);
void Mapper506_Init(CartInfo *info);
void Mapper507_Init(CartInfo *info);
void Mapper508_Init(CartInfo *info);
void Mapper509_Init(CartInfo *info);
void Mapper510_Init(CartInfo *info);
void Mapper511_Init(CartInfo *info);
void Mapper512_Init(CartInfo *info);
void Mapper514_Init(CartInfo *info);
void Mapper516_Init(CartInfo *info);
void Mapper518_Init(CartInfo *info);
void Mapper520_Init(CartInfo *info);
void Mapper528_Init(CartInfo *info);
void Mapper533_Init(CartInfo *info);
void Mapper534_Init(CartInfo *info);
void Mapper536_Init(CartInfo *info);
void Mapper537_Init(CartInfo *info);
void Mapper538_Init(CartInfo *info);
void Mapper539_Init(CartInfo *info);
void Mapper540_Init(CartInfo *info);
void Mapper541_Init(CartInfo *info);
void Mapper542_Init(CartInfo *info);
void Mapper543_Init(CartInfo *info);
void Mapper544_Init(CartInfo *info);
void Mapper545_Init(CartInfo *info);
void Mapper546_Init(CartInfo *info);
void Mapper548_Init(CartInfo *info);
void Mapper549_Init(CartInfo *info);
void Mapper550_Init(CartInfo *info);
void Mapper552_Init(CartInfo *info);
void Mapper553_Init(CartInfo *info);
void Mapper554_Init(CartInfo *info);
void Mapper555_Init(CartInfo *info);
void Mapper556_Init(CartInfo *info);
void Mapper557_Init(CartInfo *info);
void Mapper558_Init(CartInfo *info);
void Mapper559_Init(CartInfo *info);
void Mapper561_562_Init(CartInfo *info);
void Mapper563_Init(CartInfo *info);
void Mapper564_Init(CartInfo *info);
void Mapper565_Init(CartInfo *info);
void Mapper566_Init(CartInfo *info);
void Mapper567_Init(CartInfo *info);
void Mapper568_Init(CartInfo *info);
void Mapper569_Init(CartInfo *info);
void Mapper570_Init(CartInfo *info);
void Mapper571_Init(CartInfo *info);
void Mapper572_Init(CartInfo *info);
void Mapper573_Init(CartInfo *info);
void Mapper574_Init(CartInfo *info);
void Mapper575_Init(CartInfo *info);
void Mapper576_Init(CartInfo *info);
void Mapper577_Init(CartInfo *info);
void Mapper578_Init(CartInfo *info);
void Mapper579_Init(CartInfo *info);
void Mapper580_Init(CartInfo *info);
void Mapper581_Init(CartInfo *info);
void Mapper582_Init(CartInfo *info);
void Mapper583_Init(CartInfo *info);
void Mapper584_Init(CartInfo *info);
void Mapper585_Init(CartInfo *info);
void Mapper586_Init(CartInfo *info);
void Mapper587_Init(CartInfo *info);
void Mapper588_Init(CartInfo *info);
void Mapper589_Init(CartInfo *info);
void Mapper590_Init(CartInfo *info);
void Mapper591_Init(CartInfo *info);
void Mapper592_Init(CartInfo *info);
void Mapper594_Init(CartInfo *info);
void Mapper595_Init(CartInfo *info);
void Mapper596_Init(CartInfo *info);
void Mapper597_Init(CartInfo *info);
void Mapper598_Init(CartInfo *info);
void Mapper599_Init(CartInfo *info);
void Mapper603_Init(CartInfo *info);
void Mapper605_Init(CartInfo *info);
void Mapper606_Init(CartInfo *info);
void Mapper607_Init(CartInfo *info);
void Mapper608_Init(CartInfo *info);
void Mapper609_Init(CartInfo *info);
void Mapper610_Init(CartInfo *info);
void Mapper611_Init(CartInfo *info);
void Mapper612_Init(CartInfo *info);
void Mapper613_Init(CartInfo *info);
void Mapper614_Init(CartInfo *info);
void Mapper615_Init(CartInfo *info);
void Mapper616_Init(CartInfo *info);
void Mapper617_Init(CartInfo *info);
void Mapper618_Init(CartInfo *info);
void Mapper619_Init(CartInfo *info);
void Mapper620_Init(CartInfo *info);
void Mapper621_Init(CartInfo *info);
void Mapper622_Init(CartInfo *info);
void Mapper623_Init(CartInfo *info);
void Mapper624_Init(CartInfo *info);
void Mapper625_Init(CartInfo *info);
void Mapper626_Init(CartInfo *info);
void Mapper627_Init(CartInfo *info);
void Mapper628_Init(CartInfo *info);
void Mapper629_Init(CartInfo *info);
void Mapper630_Init(CartInfo *info);
void Mapper631_Init(CartInfo *info);
void Mapper632_Init(CartInfo *info);
void Mapper633_Init(CartInfo *info);
void Mapper634_Init(CartInfo *info);
void Mapper635_Init(CartInfo *info);
void Mapper636_Init(CartInfo *info);
void Mapper637_Init(CartInfo *info);
void Mapper638_Init(CartInfo *info);
void Mapper639_Init(CartInfo *info);
void Mapper640_Init(CartInfo *info);
void Mapper81_Init(CartInfo *info);
void SA9602B_Init(CartInfo *info);
void UNL3DBlock_Init(CartInfo *info);
void UNLAX40G_Init(CartInfo *info);
void UNLAX5705_Init(CartInfo *info);
void UNLBJ56_Init(CartInfo *info);
void UNLBMW8544_Init(CartInfo *info);
void UNLCITYFIGHT_Init(CartInfo *info);
void UNLEDU2000_Init(CartInfo *info);
void UNLEH8813A_Init(CartInfo *info);
void UNLKOF97_Init(CartInfo *info);
void UNLKS202_Init(CartInfo *info);
void UNLKS7012_Init(CartInfo *info);
void UNLKS7013B_Init(CartInfo *info);
void UNLKS7016_Init(CartInfo *info);
void UNLKS7017_Init(CartInfo *info);
void UNLKS7021A_Init(CartInfo *info);
void UNLKS7030_Init(CartInfo *info);
void UNLKS7031_Init(CartInfo *info);
void UNLKS7037_Init(CartInfo *info);
void UNLKS7057_Init(CartInfo *info);
void UNLMaliSB_Init(CartInfo *info);
void UNLRT01_Init(CartInfo *info);
void UNLSHeroes_Init(CartInfo *info);
void UNLSMB2J_Init(CartInfo *info);
void UNLT230_Init(CartInfo *info);
void UNLTF1201_Init(CartInfo *info);
void UNLTH21311_Init(CartInfo *info);
void UNROM_Init(CartInfo *info);

struct BoardEntry { int number; const char *name; void (*init)(CartInfo *); };

static const BoardEntry boards[] = {
	{ 56, "UNLKS202", UNLKS202_Init },
	{ 81, "Super Gun (NTDEC N715021)", Mapper81_Init },
	{ 101, "", Mapper101_Init },
	{ 104, "CAMERICA GOLDENFIVE", Mapper104_Init },
	{ 122, "JY043", Mapper122_Init },
	{ 128, "1994 Super HiK 4-in-1", Mapper128_Init },
	{ 151, "", Mapper151_Init },
	{ 158, "TENGEN 800037", Mapper158_Init },
	{ 182, "YH-001", Mapper182_Init },
	{ 224, "KT-008", MINDKIDS_Init },
	{ 236, "Realtec 8031/8155/8099/8106", Mapper236_Init },
	{ 237, "Teletubbies / Y2K", Mapper237_Init },
	{ 239, "OK-043", Mapper239_Init },
	{ 262, "SHERO", UNLSHeroes_Init },
	{ 263, "KOF97", UNLKOF97_Init },
	{ 264, "YOKO", Mapper264_Init },
	{ 265, "T-262", Mapper265_Init },
	{ 266, "CITYFIGHT", UNLCITYFIGHT_Init },
	{ 267, "8-in-1 JY-119", Mapper267_Init },
	{ 269, "Games Xplosion 121-in-1", Mapper269_Init },
	{ 270, "VT42xx", Mapper270_Init },
	{ 271, "MGC-026", Mapper271_Init },
	{ 272, "Akumajō Special: Boku Dracula-kun", Mapper272_Init },
	{ 273, "J-3?-C", Mapper273_Init },
	{ 274, "80013-B", BMC80013B_Init },
	{ 277, "", Mapper277_Init },
	{ 280, "K-3017", Mapper280_Init },
	{ 281, "YY860417C", Mapper281_Init },
	{ 283, "GS-2004/GS-2013", Mapper283_Init },
	{ 285, "A65AS", Mapper285_Init },
	{ 286, "BS-5", BMCBS5_Init },
	{ 287, "411120-C, 811120-C", BMC411120C_Init },
	{ 288, "GKCX1", Mapper288_Init },
	{ 289, "60311C", BMC60311C_Init },
	{ 290, "NTD-03", BMCNTD03_Init },
	{ 291, "Kasheng 2-in-1 ", Mapper291_Init },
	{ 292, "DRAGONFIGHTER", UNLBMW8544_Init },
	{ 293, "NewStar 12-in-1/7-in-1", Mapper293_Init },
	{ 294, "63-1601 ", Mapper294_Init },
	{ 295, "YY860216C", Mapper295_Init },
	{ 297, "TXC 01-22110-000", Mapper297_Init },
	{ 298, "TF1201", UNLTF1201_Init },
	{ 299, "11160", BMC11160_Init },
	{ 300, "190in1", BMC190in1_Init },
	{ 301, "K-3003", Mapper301_Init },
	{ 302, "KS7057", UNLKS7057_Init },
	{ 303, "KS7017", UNLKS7017_Init },
	{ 304, "SMB2J", UNLSMB2J_Init },
	{ 305, "KS7031", UNLKS7031_Init },
	{ 306, "KS7016", UNLKS7016_Init },
	{ 307, "KS7037", UNLKS7037_Init },
	{ 308, "TH2131-1", UNLTH21311_Init },
	{ 309, "LH51", LH51_Init },
	{ 310, "K-1053", Mapper310_Init },
	{ 312, "KS7013B", UNLKS7013B_Init },
	{ 313, "RESET-TXROM", BMCRESETTXROM_Init },
	{ 315, "830134C", BMC830134C_Init },
	{ 320, "830425C-4391T", BMC830425C4391T_Init },
	{ 321, "820310", Mapper321_Init },
	{ 322, "K-3033", BMCK3033_Init },
	{ 323, "FARID_SLROM_8-IN-1", FARIDSLROM8IN1_Init },
	{ 324, "FARID_UNROM_8-IN-1", FARIDUNROM_Init },
	{ 325, "MALISB", UNLMaliSB_Init },
	{ 326, "Contra/Gryzor", Mapper326_Init },
	{ 327, "10-24-C-A1", BMC1024CA1_Init },
	{ 328, "RT-01", UNLRT01_Init },
	{ 329, "EDU2000", UNLEDU2000_Init },
	{ 330, "Sangokushi II: Haō no Tairiku", Mapper330_Init },
	{ 331, "12-IN-1", BMC12IN1_Init },
	{ 333, "NEWSTAR-GRM070-8IN1", BMC8IN1_Init },
	{ 334, "5/20-in-1 1993 Copyright", Mapper334_Init },
	{ 335, "CTC-09", BMCCTC09_Init },
	{ 336, "K-3046", BMCK3046_Init },
	{ 337, "CTC-12IN1", BMCCTC12IN1_Init },
	{ 338, "SA005-A", BMCSA005A_Init },
	{ 339, "K-3006", BMCK3006_Init },
	{ 340, "K-3036", Mapper340_Init },
	{ 341, "TJ-03", Mapper341_Init },
	{ 343, "I030", Mapper343_Init },
	{ 344, "GN-26", BMCGN26_Init },
	{ 345, "L6IN1", BMCL6IN1_Init },
	{ 346, "KS7012", UNLKS7012_Init },
	{ 347, "KS7030", UNLKS7030_Init },
	{ 348, "830118C", BMC830118C_Init },
	{ 349, "G-146", BMCG146_Init },
	{ 350, "891227", BMC891227_Init },
	{ 351, "Techline XB", Mapper351_Init },
	{ 352, "Reset-based NROM-256", Mapper352_Init },
	{ 353, "Super Mario Family", Mapper353_Init },
	{ 355, "3D-BLOCK", UNL3DBlock_Init },
	{ 356, "7-in-1 Rockman (JY-208)", Mapper356_Init },
	{ 357, "Bit Corp 4-in-1", Mapper357_Init },
	{ 358, "YY860606C", Mapper358_Init },
	{ 359, "SB-5013/GCL8050/841242C", Mapper359_Init },
	{ 360, "Bitcorp 31-in-1", Mapper360_Init },
	{ 362, "830506C", Mapper362_Init },
	{ 363, "5069", Mapper363_Init },
	{ 364, "JY830832C", Mapper364_Init },
	{ 367, "JC-016-2 variant", Mapper367_Init },
	{ 368, "Yung-08", Mapper368_Init },
	{ 369, "N49C-300", Mapper369_Init },
	{ 372, "MMC3 PIRATE SFC-12", Mapper372_Init },
	{ 373, "MMC3 PIRATE SFC-13", Mapper373_Init },
	{ 374, "95/96 Super HiK 4-in-1", Mapper374_Init },
	{ 375, "135-in-1", Mapper375_Init },
	{ 376, "YY841155C", Mapper376_Init },
	{ 377, "JY-111/JY-112", Mapper377_Init },
	{ 378, "8-in-1 AOROM+UNROM", Mapper378_Init },
	{ 379, "35BH-1", Mapper379_Init },
	{ 381, "KN-42", Mapper381_Init },
	{ 382, "830928C", Mapper382_Init },
	{ 383, "YY840708C", Mapper383_Init },
	{ 384, "L1A16", Mapper384_Init },
	{ 385, "NTDEC 2779", Mapper385_Init },
	{ 386, "YY860729C", Mapper386_Init },
	{ 387, "YY850735C", Mapper387_Init },
	{ 388, "YY850835C", Mapper388_Init },
	{ 389, "Caltron 9-in-1", Mapper389_Init },
	{ 390, "Realtec 8031", Mapper390_Init },
	{ 391, "BS-110", Mapper391_Init },
	{ 392, "00202650", Mapper392_Init },
	{ 393, "820720C", Mapper393_Init },
	{ 394, "HSK007", Mapper394_Init },
	{ 395, "Realtec 8210", Mapper395_Init },
	{ 396, "YY850437C", Mapper396_Init },
	{ 397, "YY850439C", Mapper397_Init },
	{ 398, "YY840820C", Mapper398_Init },
	{ 399, "BATMAP-000", Mapper399_Init },
	{ 400, "8BIT-XMAS", Mapper400_Init },
	{ 401, "BMC Super 19-in-1 (VIP19)", Mapper401_Init },
	{ 402, "831019C J-2282", J2282_Init },
	{ 403, "89433", Mapper403_Init },
	{ 404, "JY012005", Mapper404_Init },
	{ 408, "VT4FFx", Mapper408_Init },
	{ 409, "retroUSB DPCMcart", Mapper409_Init },
	{ 410, "JY-302", Mapper410_Init },
	{ 412, "Henggedianzi FK-206 JG", Mapper412_Init },
	{ 415, "0353", Mapper415_Init },
	{ 416, "4-in-1/N-32", Mapper416_Init },
	{ 417, "", Mapper417_Init },
	{ 418, "820106-C/821007C", Mapper418_Init },
	{ 420, "A971210", Mapper420_Init },
	{ 421, "SC871115C", Mapper421_Init },
	{ 428, "AB-G1L/WELL-NO-DG450", Mapper428_Init },
	{ 429, "LIKO BBG-235-8-1B", Mapper429_Init },
	{ 430, "831031C/T-308", Mapper430_Init },
	{ 431, "Realtek GN-91B", Mapper431_Init },
	{ 432, "Realtec 8090", Mapper432_Init },
	{ 433, "NC-20MB", Mapper433_Init },
	{ 434, "S-009", Mapper434_Init },
	{ 435, "F-1002", Mapper435_Init },
	{ 436, "ZLX-08", Mapper436_Init },
	{ 437, "NTDEC TH2348", Mapper437_Init },
	{ 438, "K-3071", Mapper438_Init },
	{ 439, "YS2309", Mapper439_Init },
	{ 441, "850335C", Mapper441_Init },
	{ 443, "NC-3000M", Mapper443_Init },
	{ 444, "NC-7000M/NC-8000M", Mapper444_Init },
	{ 445, "DG574B", Mapper445_Init },
	{ 446, "SMD172B_FPGA", Mapper446_Init },
	{ 447, "KL-06/GC007/KL-07", Mapper447_Init },
	{ 448, "830768C", Mapper448_Init },
	{ 449, "22-in-1 King Series", Mapper449_Init },
	{ 450, "晶太 YY841157C", Mapper450_Init },
	{ 453, "Realtec 8042", Mapper453_Init },
	{ 454, "110-in-1", Mapper454_Init },
	{ 455, "N625836", Mapper455_Init },
	{ 456, "K6C3001A", Mapper456_Init },
	{ 457, "810431C", Mapper457_Init },
	{ 458, "", Mapper458_Init },
	{ 459, "8-in-1", Mapper459_Init },
	{ 460, "FC-29-40/K-3101", Mapper460_Init },
	{ 461, "CM-9309", Mapper461_Init },
	{ 462, "BMC-971107-00G", Mapper462_Init },
	{ 463, "YH810X1", Mapper463_Init },
	{ 464, "NTDEC 9012", Mapper464_Init },
	{ 465, "ET-120", Mapper465_Init },
	{ 466, "Keybyte Computer", Mapper466_Init },
	{ 467, "47-2", Mapper467_Init },
	{ 468, "BlazePro CPLD", Mapper468_Init },
	{ 472, "830947", Mapper472_Init },
	{ 473, "KJ01A-18", Mapper473_Init },
	{ 474, "NTDEC N625231", Mapper474_Init },
	{ 475, "820215-C-A2", Mapper475_Init },
	{ 476, "Croaky Karaoke", Mapper476_Init },
	{ 477, "15-in-1", Mapper477_Init },
	{ 478, "WE7HGX", Mapper478_Init },
	{ 480, "480", Mapper480_Init },
	{ 481, "045N", Mapper481_Init },
	{ 482, "K-1079", Mapper482_Init },
	{ 483, "3927", Mapper483_Init },
	{ 484, "ESTIQUE", Mapper484_Init },
	{ 485, "0359", Mapper485_Init },
	{ 486, "KS7009", Mapper486_Init },
	{ 487, "AVE NINA-08", Mapper487_Init },
	{ 488, "HC001", Mapper488_Init },
	{ 489, "N-80", Mapper489_Init },
	{ 490, "K-3101", Mapper490_Init },
	{ 491, "Sane Ting 5-in-1", Mapper491_Init },
	{ 492, "K-3069/12-28", Mapper492_Init },
	{ 493, "AVE-NTDEC 30-in-1", Mapper493_Init },
	{ 494, "CH512K/OK-103", Mapper494_Init },
	{ 495, "N-46", Mapper495_Init },
	{ 498, "K-3011", Mapper498_Init },
	{ 499, "FC-41", Mapper499_Init },
	{ 500, "Yhc-000", Mapper500_Init },
	{ 501, "Yhc-001", Mapper501_Init },
	{ 502, "Yhc-002", Mapper502_Init },
	{ 503, "ET-170", Mapper503_Init },
	{ 504, "K-3054", Mapper504_Init },
	{ 505, "5426757A-Y2-230630", Mapper505_Init },
	{ 506, "GA-009", Mapper506_Init },
	{ 507, "A-018", Mapper507_Init },
	{ 508, "JY-014", Mapper508_Init },
	{ 509, "K-3022", Mapper509_Init },
	{ 510, "FC-53A", Mapper510_Init },
	{ 511, "1n4148", Mapper511_Init },
	{ 512, "Zhonggguo Daheng", Mapper512_Init },
	{ 513, "SA-9602B", SA9602B_Init },
	{ 514, "Subor Karaoke", Mapper514_Init },
	{ 516, "Brilliant Com Cocoma Pack", Mapper516_Init },
	{ 517, "Kkachi-wa Nolae Chingu", UNROM_Init },
	{ 518, "Subor SB96", Mapper518_Init },
	{ 519, "EH8813A", UNLEH8813A_Init },
	{ 520, "YuYuHakusho+DBZ", Mapper520_Init },
	{ 521, "DREAMTECH01", DreamTech01_Init },
	{ 522, "LH10", LH10_Init },
	{ 524, "900218", BTL900218_Init },
	{ 525, "KS7021A", UNLKS7021A_Init },
	{ 526, "BJ-56", UNLBJ56_Init },
	{ 527, "AX-40G", UNLAX40G_Init },
	{ 528, "831128C", Mapper528_Init },
	{ 529, "T-230", UNLT230_Init },
	{ 530, "AX5705", UNLAX5705_Init },
	{ 533, "Sachen 3014", Mapper533_Init },
	{ 534, "NJ064", Mapper534_Init },
	{ 535, "LH53", LH53_Init },
	{ 536, "N42S-2", Mapper536_Init },
	{ 537, "JY4M4", Mapper537_Init },
	{ 538, "60-1064-16L (FDS)", Mapper538_Init },
	{ 539, "Kid Ikarus (FDS)", Mapper539_Init },
	{ 540, "82112C", Mapper540_Init },
	{ 541, "LittleCom 160-in-1", Mapper541_Init },
	{ 542, "JYV610 830626C", Mapper542_Init },
	{ 543, "5-in-1 (CH-501)", Mapper543_Init },
	{ 544, "WAIXING FS306", Mapper544_Init },
	{ 545, "ST-80", Mapper545_Init },
	{ 546, "03-101", Mapper546_Init },
	{ 548, "CTC-15", Mapper548_Init },
	{ 549, "Kaiser KS-7016B", Mapper549_Init },
	{ 550, "", Mapper550_Init },
	{ 551, "", Mapper178_Init },
	{ 552, "TAITO X1-017", Mapper552_Init },
	{ 553, "SACHEN 3013", Mapper553_Init },
	{ 554, "KS-7010", Mapper554_Init },
	{ 555, "", Mapper555_Init },
	{ 556, "JY-215", Mapper556_Init },
	{ 557, "NTDEC 2718", Mapper557_Init },
	{ 558, "YC-03-09", Mapper558_Init },
	{ 559, "Subor Sango II", Mapper559_Init },
	{ 561, "Bung Super Game Doctor", Mapper561_562_Init },
	{ 562, "Venus Turbo Game Doctor", Mapper561_562_Init },
	{ 563, "J-2020", Mapper563_Init },
	{ 564, "bd23.pcb", Mapper564_Init },
	{ 565, "J-33-C", Mapper565_Init },
	{ 566, "ET-149", Mapper566_Init },
	{ 567, "Top Ten Variety (SF III)", Mapper567_Init },
	{ 568, "T-227", Mapper568_Init },
	{ 569, "820315-C", Mapper569_Init },
	{ 570, "9052", Mapper570_Init },
	{ 571, "JC-011", Mapper571_Init },
	{ 572, "F-648", Mapper572_Init },
	{ 573, "5068", Mapper573_Init },
	{ 574, "FC-40", Mapper574_Init },
	{ 575, "W-03", Mapper575_Init },
	{ 576, "J-2096", Mapper576_Init },
	{ 577, "KN-29", Mapper577_Init },
	{ 578, "910610", Mapper578_Init },
	{ 579, "T-215", Mapper579_Init },
	{ 580, "ET-156", Mapper580_Init },
	{ 581, "ET-82", Mapper581_Init },
	{ 582, "A9778", Mapper582_Init },
	{ 583, "8203", Mapper583_Init },
	{ 584, "ST-32", Mapper584_Init },
	{ 585, "FE-01-1", Mapper585_Init },
	{ 586, "HN-02", Mapper586_Init },
	{ 587, "3355", Mapper587_Init },
	{ 588, "ET-81", Mapper588_Init },
	{ 589, "810706", Mapper589_Init },
	{ 590, "810430", Mapper590_Init },
	{ 591, "07027/810543", Mapper591_Init },
	{ 592, "8-in-1 1991", Mapper592_Init },
	{ 594, "Rinco FSG2", Mapper594_Init },
	{ 595, "4MROM-512", Mapper595_Init },
	{ 596, "FC-49", Mapper596_Init },
	{ 597, "GN-27", Mapper597_Init },
	{ 598, "K-3021, 3936", Mapper598_Init },
	{ 599, "ET-133A", Mapper599_Init },
	{ 603, "J-2061", Mapper603_Init },
	{ 605, "New Star TX5/8IN1", Mapper605_Init },
	{ 606, "New Star T4IN1", Mapper606_Init },
	{ 607, "4705", Mapper607_Init },
	{ 608, "A-23", Mapper608_Init },
	{ 609, "63-100", Mapper609_Init },
	{ 610, "J-2042", Mapper610_Init },
	{ 611, "T-124/43-117/831049", Mapper611_Init },
	{ 612, "K-3004", Mapper612_Init },
	{ 613, "S5668 3366", Mapper613_Init },
	{ 614, "New Star 9135", Mapper614_Init },
	{ 615, "LB12in1", Mapper615_Init },
	{ 616, "K-3044", Mapper616_Init },
	{ 617, "AD-301", Mapper617_Init },
	{ 618, "FC 4-in-1 (NS32)", Mapper618_Init },
	{ 619, "68-in-1", Mapper619_Init },
	{ 620, "4782/820226", Mapper620_Init },
	{ 621, "Unmarked Predator bootleg", Mapper621_Init },
	{ 622, "3945", Mapper622_Init },
	{ 623, "J-2083", Mapper623_Init },
	{ 624, "KL-08/KL-09B", Mapper624_Init },
	{ 625, "ET-20", Mapper625_Init },
	{ 626, "90-in-1", Mapper626_Init },
	{ 627, "821134", Mapper627_Init },
	{ 628, "GC004", Mapper628_Init },
	{ 629, "Rinco 12-in-1", Mapper629_Init },
	{ 630, "200-in-1", Mapper630_Init },
	{ 631, "YS4IN1", Mapper631_Init },
	{ 632, "FC-71", Mapper632_Init },
	{ 633, "P012IN1", Mapper633_Init },
	{ 634, "125", Mapper634_Init },
	{ 635, "19-in-1", Mapper635_Init },
	{ 636, "Top_Star", Mapper636_Init },
	{ 637, "KL003", Mapper637_Init },
	{ 638, "ET-4337", Mapper638_Init },
	{ 639, "3933", Mapper639_Init },
	{ 640, "N6-H/D+RAM", Mapper640_Init },
};

static const BoardEntry *find(int num)
{
	for (const auto &b : boards)
	{
		if (b.number == num)
			return &b;
	}
	return nullptr;
}

} // namespace fceumm

bool FCEUMM_HasMapper(int num)
{
	return fceumm::find(num) != nullptr;
}

const char *FCEUMM_MapperName(int num)
{
	auto b = fceumm::find(num);
	return b ? b->name : nullptr;
}

void FCEUMM_InitMapper(int num, CartInfo *ours, const FCEUMMLoadInfo &li)
{
	auto b = fceumm::find(num);
	if (!b)
		return;
	auto &c = fceumm::iNESCart;
	memset(&c, 0, sizeof(c));
	c.iNES2 = ours->ines2 ? 1 : 0;
	c.mapper = num;
	c.submapper = ours->submapper;
	c.mirror = li.mirror;
	c.battery = ours->battery;
	c.PRGRomSize = li.prgRomSize;
	c.CHRRomSize = li.chrRomSize;
	c.PRGRamSize = ours->wram_size;
	c.PRGRamSaveSize = ours->battery_wram_size;
	c.CHRRamSize = li.chrRamSize >= 0 ? li.chrRamSize : ours->vram_size;
	c.CHRRamSaveSize = li.chrRamSize >= 0 ? 0 : ours->battery_vram_size;
	c.miscROMSize = li.miscRomSize;
	c.miscROMNumber = li.miscRomNumber;
	c.totalFileSize = li.totalFileSize;
	c.region = li.region;
	memcpy(c.MD5, ours->MD5, sizeof(c.MD5));
	c.PRGCRC32 = li.prgCRC32;
	c.CHRCRC32 = li.chrCRC32;
	c.CRC32 = ours->CRC32;
	b->init(&c);
	ours->Power = c.Power;
	ours->Reset = c.Reset;
	ours->Close = c.Close;
	for (int i = 0; i < 4; i++)
	{
		if (c.SaveGame[i] && c.SaveGameLen[i])
			ours->addSaveGameBuf(c.SaveGame[i], c.SaveGameLen[i]);
	}
}
