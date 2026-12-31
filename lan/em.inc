/*******************************************************************************

  Copyright (c) 2001-2005, Intel Corporation
  All rights reserved.

  Redistribution and use in source and binary forms, with or without
  modification, are permitted provided that the following conditions are met:

   1. Redistributions of source code must retain the above copyright notice,
      this list of conditions and the following disclaimer.

   2. Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.

   3. Neither the name of the Intel Corporation nor the names of its
      contributors may be used to endorse or promote products derived from
      this software without specific prior written permission.

  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
  POSSIBILITY OF SUCH DAMAGE.

*******************************************************************************/

/* Для Runix собрано скриптом из драйвера OpenBSD em (if_em_hw.c, if_em_hw.h, if_em.c): всё, что работает с самой микросхемой. */
#define usec_delay(x)		DELAY(x)
#define msec_delay(x)		DELAY(1000*(x))
/* TODO: Should we be paranoid about delaying in interrupt context? */
#define msec_delay_irq(x)	DELAY(1000*(x))

#define MSGOUT(S, A, B)		printf(S "\n", A, B)
#define DEBUGFUNC(F)		DEBUGOUT(F);
#ifdef DBG
	#define DEBUGOUT(S)			printf(S "\n")
	#define DEBUGOUT1(S,A)			printf(S "\n",A)
	#define DEBUGOUT2(S,A,B)		printf(S "\n",A,B)
	#define DEBUGOUT3(S,A,B,C)		printf(S "\n",A,B,C)
	#define DEBUGOUT7(S,A,B,C,D,E,F,G)	printf(S "\n",A,B,C,D,E,F,G)
#else
	#define DEBUGOUT(S)
	#define DEBUGOUT1(S,A)
	#define DEBUGOUT2(S,A,B)
	#define DEBUGOUT3(S,A,B,C)
	#define DEBUGOUT7(S,A,B,C,D,E,F,G)
#endif

#define CMD_MEM_WRT_INVALIDATE		0x0010  /* BIT_4 */

struct em_osdep {
	bus_space_tag_t		mem_bus_space_tag;
	bus_space_handle_t	mem_bus_space_handle;
	bus_space_tag_t		io_bus_space_tag;
	bus_space_handle_t	io_bus_space_handle;
	bus_space_tag_t		flash_bus_space_tag;
	bus_space_handle_t	flash_bus_space_handle;
	struct device		*dev;

	struct pci_attach_args	em_pa;

	bus_size_t		em_memsize;
	bus_addr_t		em_membase;
	bus_size_t		em_iosize;
	bus_addr_t		em_iobase;
	bus_size_t		em_flashsize;
	bus_addr_t		em_flashbase;
	size_t			em_flashoffset;
};

#define E1000_WRITE_FLUSH(hw)	E1000_READ_REG(hw, STATUS)

/* Read from an absolute offset in the adapter's memory space */
#define E1000_READ_OFFSET(hw, offset) \
	bus_space_read_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			  offset)

/* Write to an absolute offset in the adapter's memory space */
#define E1000_WRITE_OFFSET(hw, offset, value) \
	bus_space_write_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			   offset, value)

/* Convert a register name to its offset in the adapter's memory space */
#define E1000_REG_TR(hw, reg)						\
	((hw)->mac_type >= em_82543 ?					\
	     reg : em_translate_82542_register(reg))

/* Register READ/WRITE macros */

#define E1000_READ_REG(hw, reg) \
	bus_space_read_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			  E1000_REG_TR(hw, E1000_##reg))

#define E1000_WRITE_REG(hw, reg, value) \
	bus_space_write_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			   E1000_REG_TR(hw, E1000_##reg), \
			   value)

#define EM_READ_REG(hw, reg) \
	bus_space_read_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			  reg)

#define EM_WRITE_REG(hw, reg, value) \
	bus_space_write_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			   reg, value)

#define EM_READ_REG_ARRAY(hw, reg, index)				\
	bus_space_read_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
	    ((struct em_osdep *)(hw)->back)->mem_bus_space_handle,	\
	    reg + ((index) << 2))

#define EM_WRITE_REG_ARRAY(hw, reg, index, value)			\
	bus_space_write_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
	    ((struct em_osdep *)(hw)->back)->mem_bus_space_handle,	\
	    reg + ((index) << 2), value)

#define E1000_READ_REG_ARRAY(hw, reg, index) \
	bus_space_read_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			   E1000_REG_TR(hw, E1000_##reg) + ((index) << 2))

#define E1000_WRITE_REG_ARRAY(hw, reg, index, value) \
	bus_space_write_4(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			   E1000_REG_TR(hw, E1000_##reg) + ((index) << 2), \
			   value)

#define E1000_READ_REG_ARRAY_DWORD E1000_READ_REG_ARRAY
#define E1000_WRITE_REG_ARRAY_DWORD E1000_WRITE_REG_ARRAY

#define E1000_WRITE_REG_ARRAY_BYTE(hw, reg, index, value) \
	bus_space_write_1(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			   E1000_REG_TR(hw, E1000_##reg) + index, \
			   value)

#define E1000_WRITE_REG_ARRAY_WORD(hw, reg, index, value) \
	bus_space_write_2(((struct em_osdep *)(hw)->back)->mem_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->mem_bus_space_handle, \
			   E1000_REG_TR(hw, E1000_##reg) + (index << 1), \
			   value)

#define E1000_READ_ICH_FLASH_REG(hw, reg) \
	bus_space_read_4(((struct em_osdep *)(hw)->back)->flash_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->flash_bus_space_handle, \
			 ((struct em_osdep *)(hw)->back)->em_flashoffset + reg)

#define E1000_READ_ICH_FLASH_REG16(hw, reg) \
	bus_space_read_2(((struct em_osdep *)(hw)->back)->flash_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->flash_bus_space_handle, \
			 ((struct em_osdep *)(hw)->back)->em_flashoffset + reg)

#define E1000_READ_ICH_FLASH_REG32(hw, reg) \
	bus_space_read_4(((struct em_osdep *)(hw)->back)->flash_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->flash_bus_space_handle, \
			 ((struct em_osdep *)(hw)->back)->em_flashoffset + reg)


#define E1000_WRITE_ICH_FLASH_REG8(hw, reg, value) \
	bus_space_write_1(((struct em_osdep *)(hw)->back)->flash_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->flash_bus_space_handle, \
			  ((struct em_osdep *)(hw)->back)->em_flashoffset + reg, \
			  value)

#define E1000_WRITE_ICH_FLASH_REG16(hw, reg, value) \
	bus_space_write_2(((struct em_osdep *)(hw)->back)->flash_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->flash_bus_space_handle, \
			  ((struct em_osdep *)(hw)->back)->em_flashoffset + reg, \
			  value)

#define E1000_WRITE_ICH_FLASH_REG32(hw, reg, value) \
	bus_space_write_4(((struct em_osdep *)(hw)->back)->flash_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->flash_bus_space_handle, \
			  ((struct em_osdep *)(hw)->back)->em_flashoffset + reg, \
			  value)

#define em_io_read(hw, port) \
	bus_space_read_4(((struct em_osdep *)(hw)->back)->io_bus_space_tag, \
			 ((struct em_osdep *)(hw)->back)->io_bus_space_handle, (port))

#define em_io_write(hw, port, value) \
	bus_space_write_4(((struct em_osdep *)(hw)->back)->io_bus_space_tag, \
			  ((struct em_osdep *)(hw)->back)->io_bus_space_handle, \
			   (port), (value))

#ifdef DEBUG
#define EM_KASSERT(exp,msg)	do { if (!(exp)) panic msg; } while (0)
#else
#define EM_KASSERT(exp,msg)
#endif


/*******************************************************************************

  Copyright (c) 2001-2005, Intel Corporation 
  All rights reserved.
  
  Redistribution and use in source and binary forms, with or without 
  modification, are permitted provided that the following conditions are met:
  
   1. Redistributions of source code must retain the above copyright notice, 
      this list of conditions and the following disclaimer.
  
   2. Redistributions in binary form must reproduce the above copyright 
      notice, this list of conditions and the following disclaimer in the 
      documentation and/or other materials provided with the distribution.
  
   3. Neither the name of the Intel Corporation nor the names of its 
      contributors may be used to endorse or promote products derived from 
      this software without specific prior written permission.
  
  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE 
  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE 
  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE 
  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR 
  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF 
  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS 
  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN 
  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) 
  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
  POSSIBILITY OF SUCH DAMAGE.

*******************************************************************************/

/* $OpenBSD: if_em_hw.h,v 1.104 2026/11/07 06:00:20 jan Exp $ */
/* $FreeBSD: if_em_hw.h,v 1.15 2005/05/26 23:32:02 tackerman Exp $ */

/* if_em_hw.h
 * Structures, enums, and macros for the MAC
 */

#ifndef _EM_HW_H_
#define _EM_HW_H_


/* Forward declarations of structures used by the shared code */
struct em_hw;
struct em_hw_stats;

/* Enumerated types specific to the e1000 hardware */
/* Media Access Controllers */
typedef enum {
    em_undefined = 0,
    em_82542_rev2_0,
    em_82542_rev2_1,
    em_82543,
    em_82544,
    em_82540,
    em_82545,
    em_82545_rev_3,
    em_icp_xxxx,
    em_82546,
    em_82546_rev_3,
    em_82541,
    em_82541_rev_2,
    em_82547,
    em_82547_rev_2,
    em_82571,
    em_82572,
    em_82573,
    em_82574,
    em_82575,
    em_82576,
    em_82580,
    em_i350,
    em_i210,
    em_80003es2lan,
    em_ich8lan,
    em_ich9lan,
    em_ich10lan,
    em_pchlan,
    em_pch2lan,
    em_pch_lpt,
    em_pch_spt,
    em_pch_cnp,
    em_pch_tgp,
    em_pch_adp,
    em_pch_mtp,
    em_pch_ptp,
    em_num_macs
} em_mac_type;

#define IS_ICH8(t)	(t >= em_ich8lan)

typedef enum {
    em_eeprom_uninitialized = 0,
    em_eeprom_spi,
    em_eeprom_microwire,
    em_eeprom_flash,
    em_eeprom_ich8,
    em_eeprom_invm,
    em_eeprom_none, /* No NVM support */
    em_num_eeprom_types
} em_eeprom_type;

/* Media Types */
typedef enum {
    em_media_type_copper = 0,
    em_media_type_fiber = 1,
    em_media_type_internal_serdes = 2,
    em_media_type_oem = 3,
    em_num_media_types
} em_media_type;

typedef enum {
    em_10_half = 0,
    em_10_full = 1,
    em_100_half = 2,
    em_100_full = 3
} em_speed_duplex_type;

struct em_shadow_ram {
    uint16_t    eeprom_word;
    boolean_t   modified;
};

/* PCI bus types */
typedef enum {
    em_bus_type_unknown = 0,
    em_bus_type_pci,
    em_bus_type_pcix,
    em_bus_type_pci_express,
    em_bus_type_cpp,
    em_bus_type_reserved
} em_bus_type;

/* PCI bus speeds */
typedef enum {
    em_bus_speed_unknown = 0,
    em_bus_speed_33,
    em_bus_speed_66,
    em_bus_speed_100,
    em_bus_speed_120,
    em_bus_speed_133,
    em_bus_speed_2500,
    em_bus_speed_reserved
} em_bus_speed;

/* PCI bus widths */
typedef enum {
    em_bus_width_unknown = 0,
    /* These PCIe values should literally match the possible return values
     * from config space */
    em_bus_width_pciex_1 = 1,
    em_bus_width_pciex_2 = 2,
    em_bus_width_pciex_4 = 4,
    em_bus_width_32,
    em_bus_width_64,
    em_bus_width_reserved
} em_bus_width;

/* PHY status info structure and supporting enums */
typedef enum {
    em_cable_length_50 = 0,
    em_cable_length_50_80,
    em_cable_length_80_110,
    em_cable_length_110_140,
    em_cable_length_140,
    em_cable_length_undefined = 0xFF
} em_cable_length;

typedef enum {
    em_gg_cable_length_60 = 0,
    em_gg_cable_length_60_115 = 1,
    em_gg_cable_length_115_150 = 2,
    em_gg_cable_length_150 = 4
} em_gg_cable_length;

typedef enum {
    em_igp_cable_length_10  = 10,
    em_igp_cable_length_20  = 20,
    em_igp_cable_length_30  = 30,
    em_igp_cable_length_40  = 40,
    em_igp_cable_length_50  = 50,
    em_igp_cable_length_60  = 60,
    em_igp_cable_length_70  = 70,
    em_igp_cable_length_80  = 80,
    em_igp_cable_length_90  = 90,
    em_igp_cable_length_100 = 100,
    em_igp_cable_length_110 = 110,
    em_igp_cable_length_115 = 115,
    em_igp_cable_length_120 = 120,
    em_igp_cable_length_130 = 130,
    em_igp_cable_length_140 = 140,
    em_igp_cable_length_150 = 150,
    em_igp_cable_length_160 = 160,
    em_igp_cable_length_170 = 170,
    em_igp_cable_length_180 = 180
} em_igp_cable_length;

typedef enum {
    em_10bt_ext_dist_enable_normal = 0,
    em_10bt_ext_dist_enable_lower,
    em_10bt_ext_dist_enable_undefined = 0xFF
} em_10bt_ext_dist_enable;

typedef enum {
    em_rev_polarity_normal = 0,
    em_rev_polarity_reversed,
    em_rev_polarity_undefined = 0xFF
} em_rev_polarity;

typedef enum {
    em_downshift_normal = 0,
    em_downshift_activated,
    em_downshift_undefined = 0xFF
} em_downshift;

typedef enum {
    em_smart_speed_default = 0,
    em_smart_speed_on,
    em_smart_speed_off
} em_smart_speed;

typedef enum {
    em_polarity_reversal_enabled = 0,
    em_polarity_reversal_disabled,
    em_polarity_reversal_undefined = 0xFF
} em_polarity_reversal;

typedef enum {
    em_auto_x_mode_manual_mdi = 0,
    em_auto_x_mode_manual_mdix,
    em_auto_x_mode_auto1,
    em_auto_x_mode_auto2,
    em_auto_x_mode_undefined = 0xFF
} em_auto_x_mode;

typedef enum {
    em_1000t_rx_status_not_ok = 0,
    em_1000t_rx_status_ok,
    em_1000t_rx_status_undefined = 0xFF
} em_1000t_rx_status;

typedef enum {
    em_phy_m88 = 0,
    em_phy_igp,
    em_phy_igp_2,
    em_phy_gg82563,
    em_phy_igp_3,
    em_phy_ife,
    em_phy_bm,		/* phy used in i82574L, ICH10 and some ICH9 */
    em_phy_oem,
    em_phy_82577,
    em_phy_82578,
    em_phy_82579,
    em_phy_i217,
    em_phy_82580,
    em_phy_rtl8211,
    em_phy_undefined = 0xFF
} em_phy_type;

typedef enum {
    em_ms_hw_default = 0,
    em_ms_force_master,
    em_ms_force_slave,
    em_ms_auto
} em_ms_type;

typedef enum {
    em_ffe_config_enabled = 0,
    em_ffe_config_active,
    em_ffe_config_blocked
} em_ffe_config;

typedef enum {
    em_dsp_config_disabled = 0,
    em_dsp_config_enabled,
    em_dsp_config_activated,
    em_dsp_config_undefined = 0xFF
} em_dsp_config;

struct em_phy_info {
    em_cable_length cable_length;
    em_10bt_ext_dist_enable extended_10bt_distance;
    em_rev_polarity cable_polarity;
    em_downshift downshift;
    em_polarity_reversal polarity_correction;
    em_auto_x_mode mdix_mode;
    em_1000t_rx_status local_rx;
    em_1000t_rx_status remote_rx;
};

struct em_phy_stats {
    uint32_t idle_errors;
    uint32_t receive_errors;
};

struct em_eeprom_info {
    em_eeprom_type type;
    uint16_t word_size;
    uint16_t opcode_bits;
    uint16_t address_bits;
    uint16_t delay_usec;
    uint16_t page_size;
    boolean_t use_eerd;
    boolean_t use_eewr;
};

/* Flex ASF Information */
#define E1000_HOST_IF_MAX_SIZE  2048

typedef enum {
    em_byte_align = 0,
    em_word_align = 1,
    em_dword_align = 2
} em_align_type;

/* Error Codes */
#define E1000_SUCCESS      0
#define E1000_ERR_EEPROM   1
#define E1000_ERR_PHY      2
#define E1000_ERR_CONFIG   3
#define E1000_ERR_PARAM    4
#define E1000_ERR_MAC_TYPE 5
#define E1000_ERR_PHY_TYPE 6
#define E1000_ERR_RESET   9
#define E1000_ERR_MASTER_REQUESTS_PENDING 10
#define E1000_ERR_HOST_INTERFACE_COMMAND 11
#define E1000_BLK_PHY_RESET   12
#define E1000_ERR_SWFW_SYNC 13
#define E1000_NOT_IMPLEMENTED 14
#define E1000_DEFER_INIT 15

#define E1000_BYTE_SWAP_WORD(_value) ((((_value) & 0x00ff) << 8) | \
                                     (((_value) & 0xff00) >> 8))

/* Function prototypes */
/* Initialization */
struct em_softc;

/* Link Configuration */

/* PHY */

/* EEPROM Functions */

#define E1000_MNG_DHCP_TX_PAYLOAD_CMD   64
#define E1000_HI_MAX_MNG_DATA_LENGTH    0x6F8   /* Host Interface data length */

#define E1000_MNG_DHCP_COMMAND_TIMEOUT  10      /* Time in ms to process MNG command */
#define E1000_MNG_DHCP_COOKIE_OFFSET    0x6F0   /* Cookie offset */
#define E1000_MNG_DHCP_COOKIE_LENGTH    0x10    /* Cookie length */
#define E1000_MNG_IAMT_MODE             0x3
#define E1000_MNG_ICH_IAMT_MODE         0x2
#define E1000_IAMT_SIGNATURE            0x544D4149 /* Intel(R) Active Management Technology signature */

#define E1000_MNG_DHCP_COOKIE_STATUS_PARSING_SUPPORT 0x1 /* DHCP parsing enabled */
#define E1000_MNG_DHCP_COOKIE_STATUS_VLAN_SUPPORT    0x2 /* DHCP parsing enabled */
#define E1000_VFTA_ENTRY_SHIFT                       0x5
#define E1000_VFTA_ENTRY_MASK                        0x7F
#define E1000_VFTA_ENTRY_BIT_SHIFT_MASK              0x1F

struct em_host_mng_command_header {
    uint8_t command_id;
    uint8_t checksum;
    uint16_t reserved1;
    uint16_t reserved2;
    uint16_t command_length;
};

struct em_host_mng_command_info {
    struct em_host_mng_command_header command_header;  /* Command Head/Command Result Head has 4 bytes */
    uint8_t command_data[E1000_HI_MAX_MNG_DATA_LENGTH];   /* Command data can length 0..0x658*/
};
struct em_host_mng_dhcp_cookie{
    uint32_t signature;
    uint8_t status;
    uint8_t reserved0;
    uint16_t vlan_id;
    uint32_t reserved1;
    uint16_t reserved2;
    uint8_t reserved3;
    uint8_t checksum;
};


/* Filters (multicast, vlan, receive) */

/* Adaptive IFS Functions */

/* Everything else */
/* Port I/O is only supported on 82544 and newer */

#ifndef E1000_READ_REG_IO
#define E1000_READ_REG_IO(a, reg) \
    em_read_reg_io((a), E1000_##reg)
#define E1000_WRITE_REG_IO(a, reg, val) \
    em_write_reg_io((a), E1000_##reg, val)
#endif

/* PCI Device IDs */
#define E1000_DEV_ID_82542               0x1000
#define E1000_DEV_ID_82543GC_FIBER       0x1001
#define E1000_DEV_ID_82543GC_COPPER      0x1004
#define E1000_DEV_ID_82544EI_COPPER      0x1008
#define E1000_DEV_ID_82544EI_FIBER       0x1009
#define E1000_DEV_ID_82544GC_COPPER      0x100C
#define E1000_DEV_ID_82544GC_LOM         0x100D
#define E1000_DEV_ID_82540EM             0x100E
#define E1000_DEV_ID_82540EM_LOM         0x1015
#define E1000_DEV_ID_82540EP_LOM         0x1016
#define E1000_DEV_ID_82540EP             0x1017
#define E1000_DEV_ID_82540EP_LP          0x101E
#define E1000_DEV_ID_82545EM_COPPER      0x100F
#define E1000_DEV_ID_82545EM_FIBER       0x1011
#define E1000_DEV_ID_82545GM_COPPER      0x1026
#define E1000_DEV_ID_82545GM_FIBER       0x1027
#define E1000_DEV_ID_82545GM_SERDES      0x1028
#define E1000_DEV_ID_82546EB_COPPER      0x1010
#define E1000_DEV_ID_82546EB_FIBER       0x1012
#define E1000_DEV_ID_82546EB_QUAD_COPPER 0x101D
#define E1000_DEV_ID_82541EI             0x1013
#define E1000_DEV_ID_82541EI_MOBILE      0x1018
#define E1000_DEV_ID_82541ER_LOM         0x1014
#define E1000_DEV_ID_82541ER             0x1078
#define E1000_DEV_ID_82547GI             0x1075
#define E1000_DEV_ID_82541GI             0x1076
#define E1000_DEV_ID_82541GI_MOBILE      0x1077
#define E1000_DEV_ID_82541GI_LF          0x107C
#define E1000_DEV_ID_82546GB_COPPER      0x1079
#define E1000_DEV_ID_82546GB_FIBER       0x107A
#define E1000_DEV_ID_82546GB_SERDES      0x107B
#define E1000_DEV_ID_82546GB_PCIE        0x108A
#define E1000_DEV_ID_82546GB_QUAD_COPPER 0x1099
#define E1000_DEV_ID_82547EI             0x1019
#define E1000_DEV_ID_82547EI_MOBILE      0x101A
#define E1000_DEV_ID_82571EB_COPPER      0x105E
#define E1000_DEV_ID_82571EB_FIBER       0x105F
#define E1000_DEV_ID_82571EB_SERDES      0x1060
#define E1000_DEV_ID_82571EB_SERDES_DUAL 0x10D9
#define E1000_DEV_ID_82571EB_SERDES_QUAD 0x10DA
#define E1000_DEV_ID_82571EB_QUAD_COPPER 0x10A4
#define E1000_DEV_ID_82571EB_QUAD_FIBER  0x10A5
#define E1000_DEV_ID_82571EB_QUAD_COPPER_LP 0x10BC
#define E1000_DEV_ID_82571PT_QUAD_COPPER 0x10D5
#define E1000_DEV_ID_82572EI_COPPER      0x107D
#define E1000_DEV_ID_82572EI_FIBER       0x107E
#define E1000_DEV_ID_82572EI_SERDES      0x107F
#define E1000_DEV_ID_82572EI             0x10B9
#define E1000_DEV_ID_82573E              0x108B
#define E1000_DEV_ID_82573E_IAMT         0x108C
#define E1000_DEV_ID_82573L              0x109A
#define E1000_DEV_ID_82574L              0x10D3
#define E1000_DEV_ID_82574LA             0x10F6
#define E1000_DEV_ID_82546GB_2           0x109B
#define E1000_DEV_ID_82571EB_AT          0x10A0
#define E1000_DEV_ID_82571EB_AF          0x10A1
#define E1000_DEV_ID_82573L_PL_1         0x10B0
#define E1000_DEV_ID_82573V_PM           0x10B2
#define E1000_DEV_ID_82573E_PM           0x10B3
#define E1000_DEV_ID_82573L_PL_2         0x10B4
#define E1000_DEV_ID_82546GB_QUAD_COPPER_KSP3 0x10B5
#define E1000_DEV_ID_80003ES2LAN_COPPER_DPT 0x1096
#define E1000_DEV_ID_80003ES2LAN_SERDES_DPT 0x1098
#define E1000_DEV_ID_80003ES2LAN_COPPER_SPT 0x10BA
#define E1000_DEV_ID_80003ES2LAN_SERDES_SPT 0x10BB
#define E1000_DEV_ID_ICH8_82567V_3       0x1501
#define E1000_DEV_ID_ICH8_IGP_M_AMT      0x1049
#define E1000_DEV_ID_ICH8_IGP_AMT        0x104A
#define E1000_DEV_ID_ICH8_IGP_C          0x104B
#define E1000_DEV_ID_ICH8_IFE            0x104C
#define E1000_DEV_ID_ICH8_IFE_GT         0x10C4
#define E1000_DEV_ID_ICH8_IFE_G          0x10C5
#define E1000_DEV_ID_ICH8_IGP_M          0x104D
#define E1000_DEV_ID_ICH9_IGP_M          0x10BF
#define E1000_DEV_ID_ICH9_IGP_M_AMT      0x10F5
#define E1000_DEV_ID_ICH9_IGP_M_V        0x10CB
#define E1000_DEV_ID_ICH9_IGP_AMT        0x10BD
#define E1000_DEV_ID_ICH9_BM             0x10E5
#define E1000_DEV_ID_ICH9_IGP_C          0x294C
#define E1000_DEV_ID_ICH9_IFE            0x10C0
#define E1000_DEV_ID_ICH9_IFE_GT         0x10C3
#define E1000_DEV_ID_ICH9_IFE_G          0x10C2
#define E1000_DEV_ID_ICH10_R_BM_LM       0x10CC
#define E1000_DEV_ID_ICH10_R_BM_LF       0x10CD
#define E1000_DEV_ID_ICH10_R_BM_V        0x10CE
#define E1000_DEV_ID_ICH10_D_BM_LM       0x10DE
#define E1000_DEV_ID_ICH10_D_BM_LF       0x10DF
#define E1000_DEV_ID_ICH10_D_BM_V        0x1525
#define E1000_DEV_ID_PCH_M_HV_LM         0x10EA
#define E1000_DEV_ID_PCH_M_HV_LC         0x10EB
#define E1000_DEV_ID_PCH_D_HV_DM         0x10EF
#define E1000_DEV_ID_PCH_D_HV_DC         0x10F0
#define E1000_DEV_ID_PCH2_LV_LM          0x1502
#define E1000_DEV_ID_PCH2_LV_V           0x1503
#define E1000_DEV_ID_PCH_LPT_I217_LM     0x153A
#define E1000_DEV_ID_PCH_LPT_I217_V      0x153B
#define E1000_DEV_ID_PCH_LPTLP_I218_LM   0x155A
#define E1000_DEV_ID_PCH_LPTLP_I218_V    0x1559
#define E1000_DEV_ID_PCH_I218_LM2        0x15A0
#define E1000_DEV_ID_PCH_I218_V2         0x15A1
#define E1000_DEV_ID_PCH_I218_LM3        0x15A2
#define E1000_DEV_ID_PCH_I218_V3         0x15A3
#define E1000_DEV_ID_PCH_SPT_I219_LM     0x156F
#define E1000_DEV_ID_PCH_SPT_I219_V      0x1570
#define E1000_DEV_ID_PCH_SPT_I219_LM2    0x15B7
#define E1000_DEV_ID_PCH_SPT_I219_V2     0x15B8
#define E1000_DEV_ID_PCH_LBG_I219_LM3    0x15B9
#define E1000_DEV_ID_PCH_SPT_I219_LM4    0x15D7
#define E1000_DEV_ID_PCH_SPT_I219_V4     0x15D8
#define E1000_DEV_ID_PCH_SPT_I219_LM5    0x15E3
#define E1000_DEV_ID_PCH_SPT_I219_V5     0x15D6
#define E1000_DEV_ID_PCH_CNP_I219_LM6    0x15BD
#define E1000_DEV_ID_PCH_CNP_I219_V6     0x15BE
#define E1000_DEV_ID_PCH_CNP_I219_LM7    0x15BB
#define E1000_DEV_ID_PCH_CNP_I219_V7     0x15BC
#define E1000_DEV_ID_PCH_ICP_I219_LM8    0x15DF
#define E1000_DEV_ID_PCH_ICP_I219_V8     0x15E0
#define E1000_DEV_ID_PCH_ICP_I219_LM9    0x15E1
#define E1000_DEV_ID_PCH_ICP_I219_V9     0x15E2
#define E1000_DEV_ID_PCH_CMP_I219_LM10   0x0D4E
#define E1000_DEV_ID_PCH_CMP_I219_V10    0x0D4F
#define E1000_DEV_ID_PCH_CMP_I219_LM11   0x0D4C
#define E1000_DEV_ID_PCH_CMP_I219_V11    0x0D4D
#define E1000_DEV_ID_PCH_CMP_I219_LM12   0x0D53
#define E1000_DEV_ID_PCH_CMP_I219_V12    0x0D55
#define E1000_DEV_ID_PCH_TGP_I219_LM13   0x15FB
#define E1000_DEV_ID_PCH_TGP_I219_V13    0x15FC
#define E1000_DEV_ID_PCH_TGP_I219_LM14   0x15F9
#define E1000_DEV_ID_PCH_TGP_I219_V14    0x15FA
#define E1000_DEV_ID_PCH_TGP_I219_LM15   0x15F4
#define E1000_DEV_ID_PCH_TGP_I219_V15    0x15F5
#define E1000_DEV_ID_PCH_ADP_I219_LM16   0x1A1E
#define E1000_DEV_ID_PCH_ADP_I219_V16    0x1A1F
#define E1000_DEV_ID_PCH_ADP_I219_LM17   0x1A1C
#define E1000_DEV_ID_PCH_ADP_I219_V17    0x1A1D
#define E1000_DEV_ID_PCH_MTP_I219_LM18   0x550A
#define E1000_DEV_ID_PCH_MTP_I219_V18    0x550B
#define E1000_DEV_ID_PCH_MTP_I219_LM19   0x550C
#define E1000_DEV_ID_PCH_MTP_I219_V19    0x550D
#define E1000_DEV_ID_PCH_LNP_I219_LM20   0x550E
#define E1000_DEV_ID_PCH_LNP_I219_V20    0x550F
#define E1000_DEV_ID_PCH_LNP_I219_LM21   0x5510
#define E1000_DEV_ID_PCH_LNP_I219_V21    0x5511
#define E1000_DEV_ID_PCH_RPL_I219_LM22   0x0DC7
#define E1000_DEV_ID_PCH_RPL_I219_V22    0x0DC8
#define E1000_DEV_ID_PCH_RPL_I219_LM23   0x0DC5
#define E1000_DEV_ID_PCH_RPL_I219_V23    0x0DC6
#define E1000_DEV_ID_PCH_ARL_I219_LM24   0x57A0
#define E1000_DEV_ID_PCH_ARL_I219_V24    0x57A1
#define E1000_DEV_ID_PCH_PTP_I219_LM25   0x57B3
#define E1000_DEV_ID_PCH_PTP_I219_V25    0x57B4
#define E1000_DEV_ID_PCH_WCL_I219_LM27   0x57B7
#define E1000_DEV_ID_PCH_WCL_I219_V27    0x57B8

#define E1000_DEV_ID_82575EB_PT          0x10A7
#define E1000_DEV_ID_82575EB_PF          0x10A9
#define E1000_DEV_ID_82575GB_QP          0x10D6
#define E1000_DEV_ID_82575GB_QP_PM       0x10E2
#define E1000_DEV_ID_82576               0x10C9
#define E1000_DEV_ID_82576_FIBER         0x10E6
#define E1000_DEV_ID_82576_SERDES        0x10E7
#define E1000_DEV_ID_82576_QUAD_COPPER   0x10E8
#define E1000_DEV_ID_82576_NS            0x150A
#define E1000_DEV_ID_82583V              0x150C
#define E1000_DEV_ID_82576_NS_SERDES     0x1518
#define E1000_DEV_ID_82576_SERDES_QUAD   0x150D
#define E1000_DEV_ID_82580_COPPER        0x150E
#define E1000_DEV_ID_82580_FIBER         0x150F
#define E1000_DEV_ID_82580_SERDES        0x1510
#define E1000_DEV_ID_82580_SGMII         0x1511
#define E1000_DEV_ID_82580_COPPER_DUAL   0x1516
#define E1000_DEV_ID_82580_QUAD_FIBER    0x1527
#define E1000_DEV_ID_DH89XXCC_SGMII      0x0438
#define E1000_DEV_ID_DH89XXCC_SERDES     0x043A
#define E1000_DEV_ID_DH89XXCC_BACKPLANE  0x043C
#define E1000_DEV_ID_DH89XXCC_SFP        0x0440
#define E1000_DEV_ID_I350_COPPER         0x1521
#define E1000_DEV_ID_I350_FIBER          0x1522
#define E1000_DEV_ID_I350_SERDES         0x1523
#define E1000_DEV_ID_I350_SGMII          0x1524
#define E1000_DEV_ID_82576_QUAD_CU_ET2   0x1526
#define E1000_DEV_ID_I210_COPPER	 0x1533
#define E1000_DEV_ID_I210_COPPER_OEM1	 0x1534
#define E1000_DEV_ID_I210_COPPER_IT	 0x1535
#define E1000_DEV_ID_I210_FIBER		 0x1536
#define E1000_DEV_ID_I210_SERDES	 0x1537
#define E1000_DEV_ID_I210_SGMII		 0x1538
#define E1000_DEV_ID_I210_COPPER_FLASHLESS      0x157B
#define E1000_DEV_ID_I210_SERDES_FLASHLESS      0x157C
#define E1000_DEV_ID_I211_COPPER	 0x1539
#define E1000_DEV_ID_I350_DA4            0x1546
#define E1000_DEV_ID_I354_BACKPLANE_1GBPS       0x1F40
#define E1000_DEV_ID_I354_SGMII                 0x1F41
#define E1000_DEV_ID_I354_BACKPLANE_2_5GBPS     0x1F45
#define E1000_DEV_ID_EP80579_LAN_1       0x5040
#define E1000_DEV_ID_EP80579_LAN_2       0x5044
#define E1000_DEV_ID_EP80579_LAN_3       0x5048
#define E1000_DEV_ID_EP80579_LAN_4       0x5041
#define E1000_DEV_ID_EP80579_LAN_5       0x5045
#define E1000_DEV_ID_EP80579_LAN_6       0x5049

#define NODE_ADDRESS_SIZE 6
#define ETH_LENGTH_OF_ADDRESS 6

/* MAC decode size is 128K - This is the size of BAR0 */
#define MAC_DECODE_SIZE (128 * 1024)

#define E1000_82542_2_0_REV_ID 2
#define E1000_82542_2_1_REV_ID 3
#define E1000_REVISION_0       0
#define E1000_REVISION_1       1
#define E1000_REVISION_2       2
#define E1000_REVISION_3       3

#define SPEED_10    10
#define SPEED_100   100
#define SPEED_1000  1000
#define HALF_DUPLEX 1
#define FULL_DUPLEX 2

/* The sizes (in bytes) of a ethernet packet */
#define ENET_HEADER_SIZE             14
#define MAXIMUM_ETHERNET_FRAME_SIZE  1518 /* With FCS */
#define MINIMUM_ETHERNET_FRAME_SIZE  64   /* With FCS */
#define ETHERNET_FCS_SIZE            4
#define MAXIMUM_ETHERNET_PACKET_SIZE \
    (MAXIMUM_ETHERNET_FRAME_SIZE - ETHERNET_FCS_SIZE)
#define MINIMUM_ETHERNET_PACKET_SIZE \
    (MINIMUM_ETHERNET_FRAME_SIZE - ETHERNET_FCS_SIZE)
#define CRC_LENGTH                   ETHERNET_FCS_SIZE
#define MAX_JUMBO_FRAME_SIZE         0x3F00

/* 802.1q VLAN Packet Sizes */
#define VLAN_TAG_SIZE  4     /* 802.3ac tag (not DMAed) */

/* Ethertype field values */
#define ETHERNET_IEEE_VLAN_TYPE 0x8100  /* 802.3ac packet */
#define ETHERNET_IP_TYPE        0x0800  /* IP packets */
#define ETHERNET_ARP_TYPE       0x0806  /* Address Resolution Protocol (ARP) */

/* Packet Header defines */
#define IP_PROTOCOL_TCP    6
#define IP_PROTOCOL_UDP    0x11

/* This defines the bits that are set in the Interrupt Mask
 * Set/Read Register.  Each bit is documented below:
 *   o RXDMT0 = Receive Descriptor Minimum Threshold hit (ring 0)
 *   o RXSEQ  = Receive Sequence Error
 */
#define POLL_IMS_ENABLE_MASK ( \
    E1000_IMS_RXDMT0 |         \
    E1000_IMS_RXSEQ)

/* This defines the bits that are set in the Interrupt Mask
 * Set/Read Register.  Each bit is documented below:
 *   o RXT0   = Receiver Timer Interrupt (ring 0)
 *   o TXDW   = Transmit Descriptor Written Back
 *   o RXDMT0 = Receive Descriptor Minimum Threshold hit (ring 0)
 *   o RXSEQ  = Receive Sequence Error
 *   o RXO    = Receive Overrun
 *   o LSC    = Link Status Change
 */
#define IMS_ENABLE_MASK ( \
    E1000_IMS_RXT0   |    \
    E1000_IMS_TXDW   |    \
    E1000_IMS_RXDMT0 |    \
    E1000_IMS_RXSEQ  |    \
    E1000_IMS_RXO    |    \
    E1000_IMS_LSC)

/* Additional interrupts need to be handled for em_ich8lan:
    DSW = The FW changed the status of the DISSW bit in FWSM
    PHYINT = The LAN connected device generates an interrupt
    EPRST = Manageability reset event */
#define IMS_ICH8LAN_ENABLE_MASK (\
    E1000_IMS_DSW   | \
    E1000_IMS_PHYINT | \
    E1000_IMS_EPRST)

/* Number of high/low register pairs in the RAR. The RAR (Receive Address
 * Registers) holds the directed and multicast addresses that we monitor. We
 * reserve one of these spots for our directed address, allowing us room for
 * E1000_RAR_ENTRIES - 1 multicast addresses.
 */
#define E1000_RAR_ENTRIES		15
#define E1000_RAR_ENTRIES_ICH8LAN	 7
#define E1000_RAR_ENTRIES_82575		16
#define E1000_RAR_ENTRIES_82576		24
#define E1000_RAR_ENTRIES_82580		24
#define E1000_RAR_ENTRIES_I350		32

#define MIN_NUMBER_OF_DESCRIPTORS  8
#define MAX_NUMBER_OF_DESCRIPTORS  0xFFF8

/* Receive Descriptor */
struct em_rx_desc {
    uint64_t buffer_addr; /* Address of the descriptor's data buffer */
    uint16_t length;     /* Length of data DMAed into data buffer */
    uint16_t csum;       /* Packet checksum */
    uint8_t status;      /* Descriptor status */
    uint8_t errors;      /* Descriptor Errors */
    uint16_t special;
};

/* Receive Descriptor - Extended */
union em_rx_desc_extended {
    struct {
        uint64_t buffer_addr;
        uint64_t reserved;
    } read;
    struct {
        struct {
            uint32_t mrq;              /* Multiple Rx Queues */
            union {
                uint32_t rss;          /* RSS Hash */
                struct {
                    uint16_t ip_id;    /* IP id */
                    uint16_t csum;     /* Packet Checksum */
                } csum_ip;
            } hi_dword;
        } lower;
        struct {
            uint32_t status_error;     /* ext status/error */
            uint16_t length;
            uint16_t vlan;             /* VLAN tag */
        } upper;
    } wb;  /* writeback */
};

#define MAX_PS_BUFFERS 4
/* Receive Descriptor - Packet Split */
union em_rx_desc_packet_split {
    struct {
        /* one buffer for protocol header(s), three data buffers */
        uint64_t buffer_addr[MAX_PS_BUFFERS];
    } read;
    struct {
        struct {
            uint32_t mrq;              /* Multiple Rx Queues */
            union {
                uint32_t rss;          /* RSS Hash */
                struct {
                    uint16_t ip_id;    /* IP id */
                    uint16_t csum;     /* Packet Checksum */
                } csum_ip;
            } hi_dword;
        } lower;
        struct {
            uint32_t status_error;     /* ext status/error */
            uint16_t length0;          /* length of buffer 0 */
            uint16_t vlan;             /* VLAN tag */
        } middle;
        struct {
            uint16_t header_status;
            uint16_t length[3];        /* length of buffers 1-3 */
        } upper;
        uint64_t reserved;
    } wb; /* writeback */
};

/* Receive Descriptor bit definitions */
#define E1000_RXD_STAT_DD       0x01    /* Descriptor Done */
#define E1000_RXD_STAT_EOP      0x02    /* End of Packet */
#define E1000_RXD_STAT_IXSM     0x04    /* Ignore checksum */
#define E1000_RXD_STAT_VP       0x08    /* IEEE VLAN Packet */
#define E1000_RXD_STAT_UDPCS    0x10    /* UDP xsum calculated */
#define E1000_RXD_STAT_TCPCS    0x20    /* TCP xsum calculated */
#define E1000_RXD_STAT_IPCS     0x40    /* IP xsum calculated */
#define E1000_RXD_STAT_PIF      0x80    /* passed in-exact filter */
#define E1000_RXD_STAT_IPIDV    0x200   /* IP identification valid */
#define E1000_RXD_STAT_UDPV     0x400   /* Valid UDP checksum */
#define E1000_RXD_STAT_ACK      0x8000  /* ACK Packet indication */
#define E1000_RXD_STAT_STRIPCRC 0x1000  /* CRC has been stripped */
#define E1000_RXD_ERR_CE        0x01    /* CRC Error */
#define E1000_RXD_ERR_SE        0x02    /* Symbol Error */
#define E1000_RXD_ERR_SEQ       0x04    /* Sequence Error */
#define E1000_RXD_ERR_CXE       0x10    /* Carrier Extension Error */
#define E1000_RXD_ERR_TCPE      0x20    /* TCP/UDP Checksum Error */
#define E1000_RXD_ERR_IPE       0x40    /* IP Checksum Error */
#define E1000_RXD_ERR_RXE       0x80    /* Rx Data Error */
#define E1000_RXD_SPC_VLAN_MASK 0x0FFF  /* VLAN ID is in lower 12 bits */
#define E1000_RXD_SPC_PRI_MASK  0xE000  /* Priority is in upper 3 bits */
#define E1000_RXD_SPC_PRI_SHIFT 13
#define E1000_RXD_SPC_CFI_MASK  0x1000  /* CFI is bit 12 */
#define E1000_RXD_SPC_CFI_SHIFT 12

#define E1000_RXDEXT_STATERR_CE    0x01000000
#define E1000_RXDEXT_STATERR_SE    0x02000000
#define E1000_RXDEXT_STATERR_SEQ   0x04000000
#define E1000_RXDEXT_STATERR_CXE   0x10000000
#define E1000_RXDEXT_STATERR_TCPE  0x20000000
#define E1000_RXDEXT_STATERR_IPE   0x40000000
#define E1000_RXDEXT_STATERR_RXE   0x80000000

#define E1000_RXDPS_HDRSTAT_HDRSP        0x00008000
#define E1000_RXDPS_HDRSTAT_HDRLEN_MASK  0x000003FF

/* mask to determine if packets should be dropped due to frame errors */
#define E1000_RXD_ERR_FRAME_ERR_MASK ( \
    E1000_RXD_ERR_CE  |                \
    E1000_RXD_ERR_SE  |                \
    E1000_RXD_ERR_SEQ |                \
    E1000_RXD_ERR_CXE |                \
    E1000_RXD_ERR_RXE)

/* Same mask, but for extended and packet split descriptors */
#define E1000_RXDEXT_ERR_FRAME_ERR_MASK ( \
    E1000_RXDEXT_STATERR_CE  |            \
    E1000_RXDEXT_STATERR_SE  |            \
    E1000_RXDEXT_STATERR_SEQ |            \
    E1000_RXDEXT_STATERR_CXE |            \
    E1000_RXDEXT_STATERR_RXE)

/* Transmit Descriptor */
struct em_tx_desc {
    uint64_t buffer_addr;       /* Address of the descriptor's data buffer */
    union {
        uint32_t data;
        struct {
            uint16_t length;    /* Data buffer length */
            uint8_t cso;        /* Checksum offset */
            uint8_t cmd;        /* Descriptor control */
        } flags;
    } lower;
    union {
        uint32_t data;
        struct {
            uint8_t status;     /* Descriptor status */
            uint8_t css;        /* Checksum start */
            uint16_t special;
        } fields;
    } upper;
};

/* Transmit Descriptor bit definitions */
#define E1000_TXD_DTYP_D     0x00100000 /* Data Descriptor */
#define E1000_TXD_DTYP_C     0x00000000 /* Context Descriptor */
#define E1000_TXD_POPTS_IXSM 0x01       /* Insert IP checksum */
#define E1000_TXD_POPTS_TXSM 0x02       /* Insert TCP/UDP checksum */
#define E1000_TXD_CMD_EOP    0x01000000 /* End of Packet */
#define E1000_TXD_CMD_IFCS   0x02000000 /* Insert FCS (Ethernet CRC) */
#define E1000_TXD_CMD_IC     0x04000000 /* Insert Checksum */
#define E1000_TXD_CMD_RS     0x08000000 /* Report Status */
#define E1000_TXD_CMD_RPS    0x10000000 /* Report Packet Sent */
#define E1000_TXD_CMD_DEXT   0x20000000 /* Descriptor extension (0 = legacy) */
#define E1000_TXD_CMD_VLE    0x40000000 /* Add VLAN tag */
#define E1000_TXD_CMD_IDE    0x80000000 /* Enable Tidv register */
#define E1000_TXD_STAT_DD    0x00000001 /* Descriptor Done */
#define E1000_TXD_STAT_EC    0x00000002 /* Excess Collisions */
#define E1000_TXD_STAT_LC    0x00000004 /* Late Collisions */
#define E1000_TXD_STAT_TU    0x00000008 /* Transmit underrun */
#define E1000_TXD_CMD_TCP    0x01000000 /* TCP packet */
#define E1000_TXD_CMD_IP     0x02000000 /* IP packet */
#define E1000_TXD_CMD_TSE    0x04000000 /* TCP Seg enable */
#define E1000_TXD_STAT_TC    0x00000004 /* Tx Underrun */

/* Offload Context Descriptor */
struct em_context_desc {
    union {
        uint32_t ip_config;
        struct {
            uint8_t ipcss;      /* IP checksum start */
            uint8_t ipcso;      /* IP checksum offset */
            uint16_t ipcse;     /* IP checksum end */
        } ip_fields;
    } lower_setup;
    union {
        uint32_t tcp_config;
        struct {
            uint8_t tucss;      /* TCP checksum start */
            uint8_t tucso;      /* TCP checksum offset */
            uint16_t tucse;     /* TCP checksum end */
        } tcp_fields;
    } upper_setup;
    uint32_t cmd_and_length;    /* */
    union {
        uint32_t data;
        struct {
            uint8_t status;     /* Descriptor status */
            uint8_t hdr_len;    /* Header length */
            uint16_t mss;       /* Maximum segment size */
        } fields;
    } tcp_seg_setup;
};

/* Offload data descriptor */
struct em_data_desc {
    uint64_t buffer_addr;       /* Address of the descriptor's buffer address */
    union {
        uint32_t data;
        struct {
            uint16_t length;    /* Data buffer length */
            uint8_t typ_len_ext;        /* */
            uint8_t cmd;        /* */
        } flags;
    } lower;
    union {
        uint32_t data;
        struct {
            uint8_t status;     /* Descriptor status */
            uint8_t popts;      /* Packet Options */
            uint16_t special;   /* */
        } fields;
    } upper;
};

/* Filters */
#define E1000_NUM_UNICAST          16   /* Unicast filter entries */
#define E1000_MC_TBL_SIZE          128  /* Multicast Filter Table (4096 bits) */
#define E1000_VLAN_FILTER_TBL_SIZE 128  /* VLAN Filter Table (4096 bits) */

#define E1000_NUM_UNICAST_ICH8LAN  7
#define E1000_MC_TBL_SIZE_ICH8LAN  32

/* Receive Address Register */
struct em_rar {
    volatile uint32_t low;      /* receive address low */
    volatile uint32_t high;     /* receive address high */
};

/* Number of entries in the Multicast Table Array (MTA). */
#define E1000_NUM_MTA_REGISTERS 128
#define E1000_NUM_MTA_REGISTERS_ICH8LAN 32

/* IPv4 Address Table Entry */
struct em_ipv4_at_entry {
    volatile uint32_t ipv4_addr;        /* IP Address (RW) */
    volatile uint32_t reserved;
};

/* Four wakeup IP addresses are supported */
#define E1000_WAKEUP_IP_ADDRESS_COUNT_MAX 4
#define E1000_IP4AT_SIZE                  E1000_WAKEUP_IP_ADDRESS_COUNT_MAX
#define E1000_IP4AT_SIZE_ICH8LAN          3
#define E1000_IP6AT_SIZE                  1

/* IPv6 Address Table Entry */
struct em_ipv6_at_entry {
    volatile uint8_t ipv6_addr[16];
};

/* Flexible Filter Length Table Entry */
struct em_fflt_entry {
    volatile uint32_t length;   /* Flexible Filter Length (RW) */
    volatile uint32_t reserved;
};

/* Flexible Filter Mask Table Entry */
struct em_ffmt_entry {
    volatile uint32_t mask;     /* Flexible Filter Mask (RW) */
    volatile uint32_t reserved;
};

/* Flexible Filter Value Table Entry */
struct em_ffvt_entry {
    volatile uint32_t value;    /* Flexible Filter Value (RW) */
    volatile uint32_t reserved;
};

/* Four Flexible Filters are supported */
#define E1000_FLEXIBLE_FILTER_COUNT_MAX 4

/* Each Flexible Filter is at most 128 (0x80) bytes in length */
#define E1000_FLEXIBLE_FILTER_SIZE_MAX  128

#define E1000_FFLT_SIZE E1000_FLEXIBLE_FILTER_COUNT_MAX
#define E1000_FFMT_SIZE E1000_FLEXIBLE_FILTER_SIZE_MAX
#define E1000_FFVT_SIZE E1000_FLEXIBLE_FILTER_SIZE_MAX

#define E1000_DISABLE_SERDES_LOOPBACK   0x0400

/* Register Set. (82543, 82544)
 *
 * Registers are defined to be 32 bits and  should be accessed as 32 bit values.
 * These registers are physically located on the NIC, but are mapped into the
 * host memory address space.
 *
 * RW - register is both readable and writable
 * RO - register is read only
 * WO - register is write only
 * R/clr - register is read only and is cleared when read
 * A - register array
 */
#define E1000_CTRL     0x00000  /* Device Control - RW */
#define E1000_CTRL_DUP 0x00004  /* Device Control Duplicate (Shadow) - RW */
#define E1000_STATUS   0x00008  /* Device Status - RO */
#define E1000_EECD     0x00010  /* EEPROM/Flash Control - RW */
#define E1000_EERD     0x00014  /* EEPROM Read - RW */
#define E1000_CTRL_EXT 0x00018  /* Extended Device Control - RW */
#define E1000_FLA      0x0001C  /* Flash Access - RW */
#define E1000_MDIC     0x00020  /* MDI Control - RW */
#define E1000_MDICNFG  0x00E04  /* MDI Config - RW */
#define E1000_SCTL     0x00024  /* SerDes Control - RW */
#define E1000_FEXTNVM  0x00028  /* Future Extended NVM register */
#define E1000_FEXTNVM3 0x0003C  /* Future Extended NVM 3 - RW */
#define E1000_FEXTNVM4 0x00024  /* Future Extended NVM 4 - RW */
#define E1000_FEXTNVM6 0x00010  /* Future Extended NVM 6 - RW */
#define E1000_FEXTNVM12 0x5BC0  /* Future Extended NVM 12 - RW */
#define E1000_FCAL     0x00028  /* Flow Control Address Low - RW */
#define E1000_FCAH     0x0002C  /* Flow Control Address High -RW */
#define E1000_FCT      0x00030  /* Flow Control Type - RW */
#define E1000_CONNSW   0x00034  /* Copper/Fiber switch control - RW */
#define E1000_VET      0x00038  /* VLAN Ether Type - RW */
#define E1000_ICR      0x000C0  /* Interrupt Cause Read - R/clr */
#define E1000_ITR      0x000C4  /* Interrupt Throttling Rate - RW */
#define E1000_ICS      0x000C8  /* Interrupt Cause Set - WO */
#define E1000_IMS      0x000D0  /* Interrupt Mask Set - RW */
#define E1000_IMC      0x000D8  /* Interrupt Mask Clear - WO */
#define E1000_IAM      0x000E0  /* Interrupt Acknowledge Auto Mask */
#define E1000_RCTL     0x00100  /* RX Control - RW */
#define E1000_GPIE     0x01514  /* General Purpose Interrupt Enable - RW */
#define E1000_EICS     0x01520  /* Ext. Interrupt Cause Set - W0 */
#define E1000_EIMS     0x01524  /* Ext. Interrupt Mask Set/Read - RW */
#define E1000_EIMC     0x01528  /* Ext. Interrupt Mask Clear - WO */
#define E1000_EIAC     0x0152C  /* Ext. Interrupt Auto Clear - RW */
#define E1000_EIAM     0x01530  /* Ext. Interrupt Ack Auto Clear Mask - RW */
#define E1000_EICR     0x01580  /* Ext. Interrupt Cause Read - R/clr */
#define E1000_EITR(_n)  (0x01680 + (0x4 * (_n)))
#define E1000_IVAR0    0x01700  /* Interrupt Vector Allocation (array) - RW */
#define E1000_IVAR_MISC 0x01740 /* IVAR for "other" causes - RW */
#define E1000_RDTR1    0x02820  /* RX Delay Timer (1) - RW */
#define E1000_RDBAL1   0x02900  /* RX Descriptor Base Address Low (1) - RW */
#define E1000_RDBAH1   0x02904  /* RX Descriptor Base Address High (1) - RW */
#define E1000_RDLEN1   0x02908  /* RX Descriptor Length (1) - RW */
#define E1000_FCTTV    0x00170  /* Flow Control Transmit Timer Value - RW */
#define E1000_TXCW     0x00178  /* TX Configuration Word - RW */
#define E1000_RXCW     0x00180  /* RX Configuration Word - RO */
#define E1000_TCTL     0x00400  /* TX Control - RW */
#define E1000_TCTL_EXT 0x00404  /* Extended TX Control - RW */
#define E1000_TIPG     0x00410  /* TX Inter-packet gap -RW */
#define E1000_TBT      0x00448  /* TX Burst Timer - RW */
#define E1000_AIT      0x00458  /* Adaptive Interframe Spacing Throttle - RW */
#define E1000_LEDCTL   0x00E00  /* LED Control - RW */
#define E1000_EXTCNF_CTRL  0x00F00  /* Extended Configuration Control */
#define E1000_EXTCNF_SIZE  0x00F08  /* Extended Configuration Size */
#define E1000_PHY_CTRL     0x00F10  /* PHY Control Register in CSR */
#define FEXTNVM_SW_CONFIG  1
#define FEXTNVM_SW_CONFIG_ICH8M (1 << 27) /* Bit redefined for ICH8M :/ */
#define E1000_PBA      0x01000  /* Packet Buffer Allocation - RW */
#define E1000_PBS      0x01008  /* Packet Buffer Size */
#define E1000_IOSFPC   0x00F28  /* TX corrupted data  */
#define E1000_EEMNGCTL 0x01010  /* MNG EEprom Control */
#define E1000_FLASH_UPDATES 1000
#define E1000_EEARBC   0x01024  /* EEPROM Auto Read Bus Control */
#define E1000_FLASHT   0x01028  /* FLASH Timer Register */
#define E1000_EEWR     0x0102C  /* EEPROM Write Register - RW */
#define E1000_FLSWCTL  0x01030  /* FLASH control register */
#define E1000_FLSWDATA 0x01034  /* FLASH data register */
#define E1000_FLSWCNT  0x01038  /* FLASH Access Counter */
#define E1000_FLOP     0x0103C  /* FLASH Opcode Register */
#define E1000_I2CCMD   0x01028  /* SFPI2C Command Register - RW */
#define E1000_ERT      0x02008  /* Early Rx Threshold - RW */
#define E1000_FCRTL    0x02160  /* Flow Control Receive Threshold Low - RW */
#define E1000_FCRTH    0x02168  /* Flow Control Receive Threshold High - RW */
#define E1000_PSRCTL   0x02170  /* Packet Split Receive Control - RW */
/* RX Descriptor Base Address Low - RW */
#define E1000_RDBAL(_n)	((_n) < 4 ? (0x02800 + ((_n) * 0x100)) :	\
    (0x0C000 + ((_n) * 0x40)))
/* RX Descriptor Base Address High - RW */
#define E1000_RDBAH(_n)	((_n) < 4 ? (0x02804 + ((_n) * 0x100)) :	\
    (0x0C004 + ((_n) * 0x40)))
/* RX Descriptor Length - RW */
#define E1000_RDLEN(_n)	((_n) < 4 ? (0x02808 + ((_n) * 0x100)) :	\
    (0x0C008 + ((_n) * 0x40)))
/* Split and Replication Receive CTRL - RW */
#define E1000_SRRCTL(_n)	((_n) < 4 ? (0x0280C + ((_n) * 0x100)) : \
    (0x0C00C + ((_n) * 0x40)))
/* RX Descriptor Head - RW */
#define E1000_RDH(_n)	((_n) < 4 ? (0x02810 + ((_n) * 0x100)) :	\
    (0x0C010 + ((_n) * 0x40)))
/* RX Descriptor Tail - RW */
#define E1000_RDT(_n)	((_n) < 4 ? (0x02818 + ((_n) * 0x100)) :	\
    (0x0C018 + ((_n) * 0x40)))
#define E1000_RDTR     0x02820  /* RX Delay Timer - RW */
#define E1000_RDBAL0   E1000_RDBAL /* RX Desc Base Address Low (0) - RW */
#define E1000_RDBAH0   E1000_RDBAH /* RX Desc Base Address High (0) - RW */
#define E1000_RDLEN0   E1000_RDLEN /* RX Desc Length (0) - RW */
#define E1000_RDTR0    E1000_RDTR  /* RX Delay Timer (0) - RW */
#define E1000_RXDCTL(_n)	((_n) < 4 ? (0x02828 + ((_n) * 0x100)) : \
    (0x0C028 + ((_n) * 0x40)))
#define E1000_RADV     0x0282C  /* RX Interrupt Absolute Delay Timer - RW */
#define E1000_RSRPD    0x02C00  /* RX Small Packet Detect - RW */
#define E1000_RAID     0x02C08  /* Receive Ack Interrupt Delay - RW */
#define E1000_TXDMAC   0x03000  /* TX DMA Control - RW */
#define E1000_KABGTXD  0x03004  /* AFE Band Gap Transmit Ref Data */
#define E1000_TDFH     0x03410  /* TX Data FIFO Head - RW */
#define E1000_TDFT     0x03418  /* TX Data FIFO Tail - RW */
#define E1000_TDFHS    0x03420  /* TX Data FIFO Head Saved - RW */
#define E1000_TDFTS    0x03428  /* TX Data FIFO Tail Saved - RW */
#define E1000_TDFPC    0x03430  /* TX Data FIFO Packet Count - RW */
/* TX Descriptor Base Address Low - RW */
#define E1000_TDBAL(_n)	((_n) < 4 ? (0x03800 + ((_n) * 0x100)) :	\
    (0x0E000 + ((_n) * 0x40)))
/* TX Descriptor Base Address High - RW */
#define E1000_TDBAH(_n)	((_n) < 4 ? (0x03804 + ((_n) * 0x100)) :	\
    (0x0E004 + ((_n) * 0x40)))
/* TX Descriptor Length - RW */
#define E1000_TDLEN(_n)	((_n) < 4 ? (0x03808 + ((_n) * 0x100)) :	\
    (0x0E008 + ((_n) * 0x40)))
/* TX Descriptor Head - RW */
#define E1000_TDH(_n)	((_n) < 4 ? (0x03810 + ((_n) * 0x100)) :	\
    (0x0E010 + ((_n) * 0x40)))
/* TX Descriptor Tail - RW */
#define E1000_TDT(_n)	((_n) < 4 ? (0x03818 + ((_n) * 0x100)) :	\
    (0x0E018 + ((_n) * 0x40)))
#define E1000_TIDV     0x03820  /* TX Interrupt Delay Value - RW */
#define E1000_TXDCTL(_n) ((_n) < 4 ? (0x03828 + ((_n) * 0x100)) :	\
    (0x0E028 + ((_n) * 0x40)))
#define E1000_TADV     0x0382C  /* TX Interrupt Absolute Delay Val - RW */
#define E1000_TSPMT    0x03830  /* TCP Segmentation PAD & Min Threshold - RW */
#define E1000_TARC0    0x03840  /* TX Arbitration Count (0) */
#define E1000_TDBAL1   0x03900  /* TX Desc Base Address Low (1) - RW */
#define E1000_TDBAH1   0x03904  /* TX Desc Base Address High (1) - RW */
#define E1000_TDLEN1   0x03908  /* TX Desc Length (1) - RW */
#define E1000_TDH1     0x03910  /* TX Desc Head (1) - RW */
#define E1000_TDT1     0x03918  /* TX Desc Tail (1) - RW */
#define E1000_TARC1    0x03940  /* TX Arbitration Count (1) */
#define E1000_CRCERRS  0x04000  /* CRC Error Count - R/clr */
#define E1000_ALGNERRC 0x04004  /* Alignment Error Count - R/clr */
#define E1000_SYMERRS  0x04008  /* Symbol Error Count - R/clr */
#define E1000_RXERRC   0x0400C  /* Receive Error Count - R/clr */
#define E1000_MPC      0x04010  /* Missed Packet Count - R/clr */
#define E1000_SCC      0x04014  /* Single Collision Count - R/clr */
#define E1000_ECOL     0x04018  /* Excessive Collision Count - R/clr */
#define E1000_MCC      0x0401C  /* Multiple Collision Count - R/clr */
#define E1000_LATECOL  0x04020  /* Late Collision Count - R/clr */
#define E1000_COLC     0x04028  /* Collision Count - R/clr */
#define E1000_DC       0x04030  /* Defer Count - R/clr */
#define E1000_TNCRS    0x04034  /* TX-No CRS - R/clr */
#define E1000_SEC      0x04038  /* Sequence Error Count - R/clr */
#define E1000_CEXTERR  0x0403C  /* Carrier Extension Error Count - R/clr */
#define E1000_RLEC     0x04040  /* Receive Length Error Count - R/clr */
#define E1000_XONRXC   0x04048  /* XON RX Count - R/clr */
#define E1000_XONTXC   0x0404C  /* XON TX Count - R/clr */
#define E1000_XOFFRXC  0x04050  /* XOFF RX Count - R/clr */
#define E1000_XOFFTXC  0x04054  /* XOFF TX Count - R/clr */
#define E1000_FCRUC    0x04058  /* Flow Control RX Unsupported Count- R/clr */
#define E1000_PRC64    0x0405C  /* Packets RX (64 bytes) - R/clr */
#define E1000_PRC127   0x04060  /* Packets RX (65-127 bytes) - R/clr */
#define E1000_PRC255   0x04064  /* Packets RX (128-255 bytes) - R/clr */
#define E1000_PRC511   0x04068  /* Packets RX (255-511 bytes) - R/clr */
#define E1000_PRC1023  0x0406C  /* Packets RX (512-1023 bytes) - R/clr */
#define E1000_PRC1522  0x04070  /* Packets RX (1024-1522 bytes) - R/clr */
#define E1000_GPRC     0x04074  /* Good Packets RX Count - R/clr */
#define E1000_BPRC     0x04078  /* Broadcast Packets RX Count - R/clr */
#define E1000_MPRC     0x0407C  /* Multicast Packets RX Count - R/clr */
#define E1000_GPTC     0x04080  /* Good Packets TX Count - R/clr */
#define E1000_GORCL    0x04088  /* Good Octets RX Count Low - R/clr */
#define E1000_GORCH    0x0408C  /* Good Octets RX Count High - R/clr */
#define E1000_GOTCL    0x04090  /* Good Octets TX Count Low - R/clr */
#define E1000_GOTCH    0x04094  /* Good Octets TX Count High - R/clr */
#define E1000_RNBC     0x040A0  /* RX No Buffers Count - R/clr */
#define E1000_RUC      0x040A4  /* RX Undersize Count - R/clr */
#define E1000_RFC      0x040A8  /* RX Fragment Count - R/clr */
#define E1000_ROC      0x040AC  /* RX Oversize Count - R/clr */
#define E1000_RJC      0x040B0  /* RX Jabber Count - R/clr */
#define E1000_MGTPRC   0x040B4  /* Management Packets RX Count - R/clr */
#define E1000_MGTPDC   0x040B8  /* Management Packets Dropped Count - R/clr */
#define E1000_MGTPTC   0x040BC  /* Management Packets TX Count - R/clr */
#define E1000_TORL     0x040C0  /* Total Octets RX Low - R/clr */
#define E1000_TORH     0x040C4  /* Total Octets RX High - R/clr */
#define E1000_TOTL     0x040C8  /* Total Octets TX Low - R/clr */
#define E1000_TOTH     0x040CC  /* Total Octets TX High - R/clr */
#define E1000_TPR      0x040D0  /* Total Packets RX - R/clr */
#define E1000_TPT      0x040D4  /* Total Packets TX - R/clr */
#define E1000_PTC64    0x040D8  /* Packets TX (64 bytes) - R/clr */
#define E1000_PTC127   0x040DC  /* Packets TX (65-127 bytes) - R/clr */
#define E1000_PTC255   0x040E0  /* Packets TX (128-255 bytes) - R/clr */
#define E1000_PTC511   0x040E4  /* Packets TX (256-511 bytes) - R/clr */
#define E1000_PTC1023  0x040E8  /* Packets TX (512-1023 bytes) - R/clr */
#define E1000_PTC1522  0x040EC  /* Packets TX (1024-1522 Bytes) - R/clr */
#define E1000_MPTC     0x040F0  /* Multicast Packets TX Count - R/clr */
#define E1000_BPTC     0x040F4  /* Broadcast Packets TX Count - R/clr */
#define E1000_TSCTC    0x040F8  /* TCP Segmentation Context TX - R/clr */
#define E1000_TSCTFC   0x040FC  /* TCP Segmentation Context TX Fail - R/clr */
#define E1000_IAC      0x04100  /* Interrupt Assertion Count */
#define E1000_RPTHC    0x04104	/* CONFLICT Rx Packets to Host Count */
#define E1000_ICRXPTC  0x04104  /* Interrupt Cause Rx Packet Timer Expire Count */
#define E1000_ICRXATC  0x04108  /* Interrupt Cause Rx Absolute Timer Expire Count */
#define E1000_ICTXPTC  0x0410C  /* Interrupt Cause Tx Packet Timer Expire Count */
#define E1000_ICTXATC  0x04110  /* Interrupt Cause Tx Absolute Timer Expire Count */
#define E1000_ICTXQEC  0x04118  /* Interrupt Cause Tx Queue Empty Count */
#define E1000_ICTXQMTC 0x0411C  /* Interrupt Cause Tx Queue Minimum Threshold Count */
#define E1000_ICRXDMTC 0x04120  /* Interrupt Cause Rx Descriptor Minimum Threshold Count */
#define E1000_ICRXOC   0x04124  /* Interrupt Cause Receiver Overrun Count */
#define E1000_SDPC     0x041A4   /* Switch Drop Packet Count */
#define E1000_PCS_CFG0 0x04200  /* PCS Configuration 0 - RW */
#define E1000_PCS_LCTL 0x04208  /* PCS Link Control - RW */
#define E1000_PCS_LSTAT 0x0420C /* PCS Link Status - RO */
#define E1000_RXCSUM   0x05000  /* RX Checksum Control - RW */
#define E1000_RFCTL    0x05008  /* Receive Filter Control*/
#define E1000_MTA      0x05200  /* Multicast Table Array - RW Array */
#define E1000_RA       0x05400  /* Receive Address - RW Array */
#define E1000_VFTA     0x05600  /* VLAN Filter Table Array - RW Array */
#define E1000_WUC      0x05800  /* Wakeup Control - RW */
#define E1000_WUFC     0x05808  /* Wakeup Filter Control - RW */
#define E1000_WUS      0x05810  /* Wakeup Status - RO */
#define E1000_MANC     0x05820  /* Management Control - RW */
#define E1000_IPAV     0x05838  /* IP Address Valid - RW */
#define E1000_IP4AT    0x05840  /* IPv4 Address Table - RW Array */
#define E1000_IP6AT    0x05880  /* IPv6 Address Table - RW Array */
#define E1000_WUPL     0x05900  /* Wakeup Packet Length - RW */
#define E1000_WUPM     0x05A00  /* Wakeup Packet Memory - RO A */
#define E1000_FFLT     0x05F00  /* Flexible Filter Length Table - RW Array */
#define E1000_FCRTV_PCH  0x05F40  /* PCH Flow Control Refresh Timer Value */
#define E1000_CRC_OFFSET 0x05F50  /* CRC Offset Register */
#define E1000_HOST_IF  0x08800  /* Host Interface */
#define E1000_FFMT     0x09000  /* Flexible Filter Mask Table - RW Array */
#define E1000_FFVT     0x09800  /* Flexible Filter Value Table - RW Array */

#define E1000_KUMCTRLSTA 0x00034 /* MAC-PHY interface - RW */
#define E1000_MDPHYA     0x0003C  /* PHY address - RW */
#define E1000_MANC2H     0x05860  /* Management Control To Host - RW */
#define E1000_SW_FW_SYNC 0x05B5C /* Software-Firmware Synchronization - RW */

#define E1000_GCR       0x05B00 /* PCI-Ex Control */
#define E1000_GSCL_1    0x05B10 /* PCI-Ex Statistic Control #1 */
#define E1000_GSCL_2    0x05B14 /* PCI-Ex Statistic Control #2 */
#define E1000_GSCL_3    0x05B18 /* PCI-Ex Statistic Control #3 */
#define E1000_GSCL_4    0x05B1C /* PCI-Ex Statistic Control #4 */
#define E1000_FACTPS    0x05B30 /* Function Active and Power State to MNG */
#define E1000_SWSM      0x05B50 /* SW Semaphore */
#define E1000_H2ME      E1000_SWSM /* Host to ME */
#define E1000_FWSM      0x05B54 /* FW Semaphore */
#define E1000_FFLT_DBG  0x05F04 /* Debug Register */
#define E1000_HICR      0x08F00 /* Host Interface Control */

/* RSS registers */
#define E1000_CPUVEC    0x02C10 /* CPU Vector Register - RW */
#define E1000_MRQC      0x05818 /* Multiple Receive Control - RW */
#define E1000_RETA(_i)	(0x05C00 + ((_i) * 4))/* Redirection Table - RW Array */
#define E1000_RSSRK(_i)	(0x05C80 + ((_i) * 4))/* RSS Random Key - RW Array */
#define E1000_RSSIM     0x05864 /* RSS Interrupt Mask */
#define E1000_RSSIR     0x05868 /* RSS Interrupt Request */

/* BMC2OS Registers */
#define E1000_B2OSPC    0x8FE0
#define E1000_B2OGPRC   0x4158
#define E1000_O2BGPTC   0x8FE4
#define E1000_O2BSPC    0x415C

/* Per Queue Packets Count */
#define E1000_PQGPRC(_i) (0x010010 + ((_i) * 0x100))
#define E1000_PQGPTC(_i) (0x010014 + ((_i) * 0x100))

/* Phy Power Management (i210 8.27.2 pag 542) */
#define	E1000_PHPM	0x0E14
#define	E1000_PHPM_SPD_EN	(1 << 0)
#define	E1000_PHPM_D0LPLU	(1 << 1)
#define	E1000_PHPM_LPLU		(1 << 2)
#define	E1000_PHPM_DIS_1000_ND0	(1 << 3)
#define	E1000_PHPM_LINK_ED	(1 << 4)
#define	E1000_PHPM_GOLINK_DISC	(1 << 5)
#define	E1000_PHPM_DIS_1000	(1 << 6)
#define	E1000_PHPM_SPD_B2B_EN	(1 << 7)
#define	E1000_PHPM_RST_COMPL	(1 << 8)
#define	E1000_PHPM_DIS_100_ND0	(1 << 9)

/* Energy Efficient Ethernet "EEE" registers */
#define E1000_IPCNFG    0x0E38 /* Internal PHY Configuration */
#define E1000_LTRC      0x01A0 /* Latency Tolerance Reporting Control */
#define E1000_EEER      0x0E30 /* Energy Efficient Ethernet "EEE" */
#define E1000_EEE_SU    0x0E34 /* EEE Setup */
#define E1000_TLPIC     0x4148 /* EEE Tx LPI Count - TLPIC */
#define E1000_RLPIC     0x414C /* EEE Rx LPI Count - RLPIC */

#define E1000_FEXTNVM3_PHY_CFG_COUNTER_MASK    0x0C000000
#define E1000_FEXTNVM3_PHY_CFG_COUNTER_50MSEC  0x08000000

#define E1000_FEXTNVM4_BEACON_DURATION_MASK    0x7
#define E1000_FEXTNVM4_BEACON_DURATION_8USEC   0x7
#define E1000_FEXTNVM4_BEACON_DURATION_16USEC  0x3

#define E1000_FEXTNVM6_REQ_PLL_CLK	0x00000100
#define E1000_FEXTNVM6_ENABLE_K1_ENTRY_CONDITION	0x00000200

#define E1000_FEXTNVM12_PHYPD_CTRL_MASK	0x00C00000
#define E1000_FEXTNVM12_PHYPD_CTRL_P1	0x00800000

/* Statistics counters collected by the MAC */
struct em_hw_stats {
    uint64_t crcerrs;
    uint64_t algnerrc;
    uint64_t symerrs;
    uint64_t rxerrc;
    uint64_t mpc;
    uint64_t scc;
    uint64_t ecol;
    uint64_t mcc;
    uint64_t latecol;
    uint64_t colc;
    uint64_t dc;
    uint64_t tncrs;
    uint64_t sec;
    uint64_t cexterr;
    uint64_t rlec;
    uint64_t xonrxc;
    uint64_t xontxc;
    uint64_t xoffrxc;
    uint64_t xofftxc;
    uint64_t fcruc;
    uint64_t prc64;
    uint64_t prc127;
    uint64_t prc255;
    uint64_t prc511;
    uint64_t prc1023;
    uint64_t prc1522;
    uint64_t gprc;
    uint64_t bprc;
    uint64_t mprc;
    uint64_t gptc;
    uint64_t gorcl;
    uint64_t gorch;
    uint64_t gotcl;
    uint64_t gotch;
    uint64_t rnbc;
    uint64_t ruc;
    uint64_t rfc;
    uint64_t roc;
    uint64_t rjc;
    uint64_t mgprc;
    uint64_t mgpdc;
    uint64_t mgptc;
    uint64_t torl;
    uint64_t torh;
    uint64_t totl;
    uint64_t toth;
    uint64_t tpr;
    uint64_t tpt;
    uint64_t ptc64;
    uint64_t ptc127;
    uint64_t ptc255;
    uint64_t ptc511;
    uint64_t ptc1023;
    uint64_t ptc1522;
    uint64_t mptc;
    uint64_t bptc;
    uint64_t tsctc;
    uint64_t tsctfc;
    uint64_t iac;
    uint64_t icrxptc;
    uint64_t icrxatc;
    uint64_t ictxptc;
    uint64_t ictxatc;
    uint64_t ictxqec;
    uint64_t ictxqmtc;
    uint64_t icrxdmtc;
    uint64_t icrxoc;
    uint64_t sdpc;
    uint64_t mngpdc;
    uint64_t mngptc;
    uint64_t mngprc;
    uint64_t b2ospc;
    uint64_t o2bgptc;
    uint64_t b2ogprc;
    uint64_t o2bspc;
    uint64_t rpthc;
};

/* Structure containing variables used by the shared code (em_hw.c) */
struct em_hw {
    uint8_t *hw_addr;
    uint8_t *flash_address;
    em_mac_type mac_type;
    em_phy_type phy_type;
    uint32_t phy_init_script;
    em_media_type media_type;
    void *back;
    struct em_shadow_ram *eeprom_shadow_ram;
    uint32_t flash_bank_size;
    uint32_t flash_base_addr;
    uint32_t fc;
    em_bus_speed bus_speed;
    em_bus_width bus_width;
    em_bus_type bus_type;
    struct em_eeprom_info eeprom;
    em_ms_type master_slave;
    em_ms_type original_master_slave;
    em_ffe_config ffe_config_state;
    uint32_t asf_firmware_present;
    uint32_t eeprom_semaphore_present;
    uint32_t swfw_sync_present;
    uint32_t swfwhw_semaphore_present;
    unsigned long io_base;
    uint32_t phy_id;
    uint32_t phy_revision;
    uint32_t phy_addr;
    uint32_t original_fc;
    uint32_t txcw;
    uint32_t autoneg_failed;
    uint32_t max_frame_size;
    uint32_t min_frame_size;
    uint32_t mc_filter_type;
    uint32_t num_mc_addrs;
    uint32_t collision_delta;
    uint32_t tx_packet_delta;
    uint32_t ledctl_default;
    uint32_t ledctl_mode1;
    uint32_t ledctl_mode2;
    boolean_t tx_pkt_filtering;
    struct em_host_mng_dhcp_cookie mng_cookie;
    uint16_t phy_spd_default;
    uint16_t autoneg_advertised;
    uint16_t pci_cmd_word;
    uint16_t fc_high_water;
    uint16_t fc_low_water;
    uint16_t fc_pause_time;
    uint16_t current_ifs_val;
    uint16_t ifs_min_val;
    uint16_t ifs_max_val;
    uint16_t ifs_step_size;
    uint16_t ifs_ratio;
    uint16_t device_id;
    uint16_t vendor_id;
    uint16_t subsystem_id;
    uint16_t subsystem_vendor_id;
    uint8_t revision_id;
    uint8_t autoneg;
    uint8_t mdix;
    uint8_t forced_speed_duplex;
    uint8_t wait_autoneg_complete;
    uint8_t dma_fairness;
    uint8_t mac_addr[NODE_ADDRESS_SIZE];
    uint8_t perm_mac_addr[NODE_ADDRESS_SIZE];
    boolean_t disable_polarity_correction;
    boolean_t speed_downgraded;
    em_smart_speed smart_speed;
    em_dsp_config dsp_config_state;
    boolean_t get_link_status;
    boolean_t serdes_link_down;
    boolean_t tbi_compatibility_en;
    boolean_t tbi_compatibility_on;
    boolean_t laa_is_present;
    boolean_t phy_reset_disable;
    boolean_t initialize_hw_bits_disable;
    boolean_t fc_send_xon;
    boolean_t fc_strict_ieee;
    boolean_t report_tx_early;
    boolean_t adaptive_ifs;
    boolean_t ifs_params_forced;
    boolean_t in_ifs_mode;
    boolean_t mng_reg_access_disabled;
    boolean_t leave_av_bit_off;
    boolean_t kmrn_lock_loss_workaround_disabled;
    boolean_t icp_xxxx_is_link_up;
    uint32_t  icp_xxxx_port_num;
    struct gcu_softc * gcu;
    uint8_t bus_func;
    uint16_t swfw;
    boolean_t eee_enable;
    int sw_flag;
    boolean_t sgmii_active;
};

#define E1000_EEPROM_SWDPIN0   0x0001   /* SWDPIN 0 EEPROM Value */
#define E1000_EEPROM_LED_LOGIC 0x0020   /* Led Logic Word */
#define E1000_EEPROM_RW_REG_DATA   16   /* Offset to data in EEPROM read/write registers */
#define E1000_EEPROM_RW_REG_DONE   2    /* Offset to READ/WRITE done bit */
#define E1000_EEPROM_RW_REG_START  1    /* First bit for telling part to start operation */
#define E1000_EEPROM_RW_ADDR_SHIFT 2    /* Shift to the address bits */
#define E1000_EEPROM_POLL_WRITE    1    /* Flag for polling for write complete */
#define E1000_EEPROM_POLL_READ     0    /* Flag for polling for read complete */
/* Register Bit Masks */
/* Device Control */
#define E1000_CTRL_FD       0x00000001  /* Full duplex.0=half; 1=full */
#define E1000_CTRL_BEM      0x00000002  /* Endian Mode.0=little,1=big */
#define E1000_CTRL_PRIOR    0x00000004  /* Priority on PCI. 0=rx,1=fair */
#define E1000_CTRL_GIO_MASTER_DISABLE 0x00000004 /*Blocks new Master requests */
#define E1000_CTRL_LRST     0x00000008  /* Link reset. 0=normal,1=reset */
#define E1000_CTRL_TME      0x00000010  /* Test mode. 0=normal,1=test */
#define E1000_CTRL_SLE      0x00000020  /* Serial Link on 0=dis,1=en */
#define E1000_CTRL_ASDE     0x00000020  /* Auto-speed detect enable */
#define E1000_CTRL_SLU      0x00000040  /* Set link up (Force Link) */
#define E1000_CTRL_ILOS     0x00000080  /* Invert Loss-Of Signal */
#define E1000_CTRL_SPD_SEL  0x00000300  /* Speed Select Mask */
#define E1000_CTRL_SPD_10   0x00000000  /* Force 10Mb */
#define E1000_CTRL_SPD_100  0x00000100  /* Force 100Mb */
#define E1000_CTRL_SPD_1000 0x00000200  /* Force 1Gb */
#define E1000_CTRL_BEM32    0x00000400  /* Big Endian 32 mode */
#define E1000_CTRL_FRCSPD   0x00000800  /* Force Speed */
#define E1000_CTRL_FRCDPX   0x00001000  /* Force Duplex */
#define E1000_CTRL_D_UD_EN  0x00002000  /* Dock/Undock enable */
#define E1000_CTRL_D_UD_POLARITY 0x00004000 /* Defined polarity of Dock/Undock indication in SDP[0] */
#define E1000_CTRL_FORCE_PHY_RESET 0x00008000 /* Reset both PHY ports, through PHYRST_N pin */
#define E1000_CTRL_LANPHYPC_OVERRIDE 0x00010000 /* SW control of LANPHYPC */
#define E1000_CTRL_LANPHYPC_VALUE    0x00020000 /* SW value of LANPHYPC */
#define E1000_CTRL_EXT_DPG_EN        0x00000008 /* Dynamic Power Gating Enable */
#define E1000_CTRL_EXT_FORCE_SMBUS   0x00000800 /* Force SMBus mode */
#define E1000_CTRL_EXT_PHYPDEN       0x00100000
#define E1000_I2CCMD_REG_ADDR_SHIFT	16
#define E1000_I2CCMD_PHY_ADDR_SHIFT	24
#define E1000_I2CCMD_OPCODE_READ	0x08000000
#define E1000_I2CCMD_OPCODE_WRITE	0x00000000
#define E1000_I2CCMD_READY		0x20000000
#define E1000_I2CCMD_ERROR		0x80000000
#define E1000_I2CCMD_SFP_DATA_ADDR(a)	(0x0000 + (a))
#define E1000_I2CCMD_SFP_DIAG_ADDR(a)	(0x0100 + (a))
#define E1000_MAX_SGMII_PHY_REG_ADDR	255
#define E1000_I2CCMD_PHY_TIMEOUT	200

#define E1000_CTRL_SWDPIN0  0x00040000  /* SWDPIN 0 value */
#define E1000_CTRL_SWDPIN1  0x00080000  /* SWDPIN 1 value */
#define E1000_CTRL_SWDPIN2  0x00100000  /* SWDPIN 2 value */
#define E1000_CTRL_SWDPIN3  0x00200000  /* SWDPIN 3 value */
#define E1000_CTRL_SWDPIO0  0x00400000  /* SWDPIN 0 Input or output */
#define E1000_CTRL_SWDPIO1  0x00800000  /* SWDPIN 1 input or output */
#define E1000_CTRL_SWDPIO2  0x01000000  /* SWDPIN 2 input or output */
#define E1000_CTRL_SWDPIO3  0x02000000  /* SWDPIN 3 input or output */
#define E1000_CTRL_RST      0x04000000  /* Global reset */
#define E1000_CTRL_RFCE     0x08000000  /* Receive Flow Control enable */
#define E1000_CTRL_TFCE     0x10000000  /* Transmit flow control enable */
#define E1000_CTRL_RTE      0x20000000  /* Routing tag enable */
#define E1000_CTRL_DEV_RST  0x20000000	/* Device Reset */
#define E1000_CTRL_VME      0x40000000  /* IEEE VLAN mode enable */
#define E1000_CTRL_PHY_RST  0x80000000  /* PHY Reset */
#define E1000_CTRL_SW2FW_INT 0x02000000  /* Initiate an interrupt to manageability engine */
#define E1000_CTRL_I2C_ENA  0x02000000  /* I2C enable */

#define E1000_CONNSW_ENRGSRC	0x4
#define E1000_PCS_CFG_PCS_EN	8
#define E1000_PCS_LCTL_FSV_1000		4
#define E1000_PCS_LCTL_FDV_FULL		8
#define E1000_PCS_LCTL_FSD		0x10
#define E1000_PCS_LCTL_FORCE_FCTRL	0x80

#define E1000_PCS_LSTS_LINK_OK		0x01
#define E1000_PCS_LSTS_SPEED_100	0x02
#define E1000_PCS_LSTS_SPEED_1000	0x04
#define E1000_PCS_LSTS_DUPLEX_FULL	0x08
#define E1000_PCS_LSTS_SYNK_OK		0x10

/* Device Status */
#define E1000_STATUS_FD         0x00000001      /* Full duplex.0=half,1=full */
#define E1000_STATUS_LU         0x00000002      /* Link up.0=no,1=link */
#define E1000_STATUS_FUNC_MASK  0x0000000C      /* PCI Function Mask */
#define E1000_STATUS_FUNC_SHIFT 2
#define E1000_STATUS_FUNC_0     0x00000000      /* Function 0 */
#define E1000_STATUS_FUNC_1     0x00000004      /* Function 1 */
#define E1000_STATUS_TXOFF      0x00000010      /* transmission paused */
#define E1000_STATUS_TBIMODE    0x00000020      /* TBI mode */
#define E1000_STATUS_SPEED_MASK 0x000000C0
#define E1000_STATUS_SPEED_10   0x00000000      /* Speed 10Mb/s */
#define E1000_STATUS_SPEED_100  0x00000040      /* Speed 100Mb/s */
#define E1000_STATUS_SPEED_1000 0x00000080      /* Speed 1000Mb/s */
#define E1000_STATUS_LAN_INIT_DONE 0x00000200   /* Lan Init Completion
                                                   by EEPROM/Flash */
#define E1000_STATUS_ASDV       0x00000300      /* Auto speed detect value */
#define E1000_STATUS_DOCK_CI    0x00000800      /* Change in Dock/Undock state. Clear on write '0'. */
#define E1000_STATUS_GIO_MASTER_ENABLE 0x00080000 /* Status of Master requests. */
#define E1000_STATUS_MTXCKOK    0x00000400      /* MTX clock running OK */
#define E1000_STATUS_PCI66      0x00000800      /* In 66MHz slot */
#define E1000_STATUS_BUS64      0x00001000      /* In 64 bit slot */
#define E1000_STATUS_PCIX_MODE  0x00002000      /* PCI-X mode */
#define E1000_STATUS_PCIX_SPEED 0x0000C000      /* PCI-X bus speed */
#define E1000_STATUS_BMC_SKU_0  0x00100000 /* BMC USB redirect disabled */
#define E1000_STATUS_DEV_RST_SET  0x00100000
#define E1000_STATUS_BMC_SKU_1  0x00200000 /* BMC SRAM disabled */
#define E1000_STATUS_BMC_SKU_2  0x00400000 /* BMC SDRAM disabled */
#define E1000_STATUS_BMC_CRYPTO 0x00800000 /* BMC crypto disabled */
#define E1000_STATUS_BMC_LITE   0x01000000 /* BMC external code execution disabled */
#define E1000_STATUS_RGMII_ENABLE 0x02000000 /* RGMII disabled */
#define E1000_STATUS_FUSE_8       0x04000000
#define E1000_STATUS_FUSE_9       0x08000000
#define E1000_STATUS_SERDES0_DIS  0x10000000 /* SERDES disabled on port 0 */
#define E1000_STATUS_SERDES1_DIS  0x20000000 /* SERDES disabled on port 1 */

/* Constants used to interpret the masked PCI-X bus speed. */
#define E1000_STATUS_PCIX_SPEED_66  0x00000000 /* PCI-X bus speed  50-66 MHz */
#define E1000_STATUS_PCIX_SPEED_100 0x00004000 /* PCI-X bus speed  66-100 MHz */
#define E1000_STATUS_PCIX_SPEED_133 0x00008000 /* PCI-X bus speed 100-133 MHz */

/* EEPROM/Flash Control */
#define E1000_EECD_SK        0x00000001 /* EEPROM Clock */
#define E1000_EECD_CS        0x00000002 /* EEPROM Chip Select */
#define E1000_EECD_DI        0x00000004 /* EEPROM Data In */
#define E1000_EECD_DO        0x00000008 /* EEPROM Data Out */
#define E1000_EECD_FWE_MASK  0x00000030
#define E1000_EECD_FWE_DIS   0x00000010 /* Disable FLASH writes */
#define E1000_EECD_FWE_EN    0x00000020 /* Enable FLASH writes */
#define E1000_EECD_FWE_SHIFT 4
#define E1000_EECD_REQ       0x00000040 /* EEPROM Access Request */
#define E1000_EECD_GNT       0x00000080 /* EEPROM Access Grant */
#define E1000_EECD_PRES      0x00000100 /* EEPROM Present */
#define E1000_EECD_SIZE      0x00000200 /* EEPROM Size (0=64 word 1=256 word) */
#define E1000_EECD_ADDR_BITS 0x00000400 /* EEPROM Addressing bits based on type
                                         * (0-small, 1-large) */
#define E1000_EECD_TYPE      0x00002000 /* EEPROM Type (1-SPI, 0-Microwire) */
#ifndef E1000_EEPROM_GRANT_ATTEMPTS
#define E1000_EEPROM_GRANT_ATTEMPTS 1000 /* EEPROM # attempts to gain grant */
#endif
#define E1000_EECD_AUTO_RD          0x00000200  /* EEPROM Auto Read done */
#define E1000_EECD_SIZE_EX_MASK     0x00007800  /* EEprom Size */
#define E1000_EECD_SIZE_EX_SHIFT    11
#define E1000_EECD_NVADDS    0x00018000 /* NVM Address Size */
#define E1000_EECD_SELSHAD   0x00020000 /* Select Shadow RAM */
#define E1000_EECD_INITSRAM  0x00040000 /* Initialize Shadow RAM */
#define E1000_EECD_FLUPD     0x00080000 /* Update FLASH */
#define E1000_EECD_AUPDEN    0x00100000 /* Enable Autonomous FLASH update */
#define E1000_EECD_SHADV     0x00200000 /* Shadow RAM Data Valid */
#define E1000_EECD_SEC1VAL   0x00400000 /* Sector One Valid */
#define E1000_EECD_SEC1VAL_VALID_MASK   (E1000_EECD_AUTO_RD | E1000_EECD_PRES)
#define E1000_EECD_SECVAL_SHIFT      22
#define E1000_STM_OPCODE     0xDB00
#define E1000_HICR_FW_RESET  0xC0

#define E1000_SHADOW_RAM_WORDS		2048
#define E1000_ICH_NVM_SIG_WORD		0x13
#define E1000_ICH_NVM_SIG_MASK		0xC000
#define E1000_ICH_NVM_VALID_SIG_MASK	0xC0
#define E1000_ICH_NVM_SIG_VALUE		0x80

/* EEPROM Read */
#define E1000_EERD_START      0x00000001 /* Start Read */
#define E1000_EERD_DONE       0x00000010 /* Read Done */
#define E1000_EERD_ADDR_SHIFT 8
#define E1000_EERD_ADDR_MASK  0x0000FF00 /* Read Address */
#define E1000_EERD_DATA_SHIFT 16
#define E1000_EERD_DATA_MASK  0xFFFF0000 /* Read Data */

/* SPI EEPROM Status Register */
#define EEPROM_STATUS_RDY_SPI  0x01
#define EEPROM_STATUS_WEN_SPI  0x02
#define EEPROM_STATUS_BP0_SPI  0x04
#define EEPROM_STATUS_BP1_SPI  0x08
#define EEPROM_STATUS_WPEN_SPI 0x80

/* Extended Device Control */
#define E1000_CTRL_EXT_GPI0_EN   0x00000001 /* Maps SDP4 to GPI0 */
#define E1000_CTRL_EXT_GPI1_EN   0x00000002 /* Maps SDP5 to GPI1 */
#define E1000_CTRL_EXT_PHYINT_EN E1000_CTRL_EXT_GPI1_EN
#define E1000_CTRL_EXT_GPI2_EN   0x00000004 /* Maps SDP6 to GPI2 */
#define E1000_CTRL_EXT_LPCD      0x00000004 /* LCD Power Cycle Done */
#define E1000_CTRL_EXT_GPI3_EN   0x00000008 /* Maps SDP7 to GPI3 */
#define E1000_CTRL_EXT_SDP4_DATA 0x00000010 /* Value of SW Definable Pin 4 */
#define E1000_CTRL_EXT_SDP5_DATA 0x00000020 /* Value of SW Definable Pin 5 */
#define E1000_CTRL_EXT_PHY_INT   E1000_CTRL_EXT_SDP5_DATA
#define E1000_CTRL_EXT_SDP6_DATA 0x00000040 /* Value of SW Definable Pin 6 */
#define E1000_CTRL_EXT_SDP7_DATA 0x00000080 /* Value of SW Definable Pin 7 */
#define E1000_CTRL_EXT_SDP3_DATA 0x00000080 /* Value of SW Definable Pin 3 */
#define E1000_CTRL_EXT_SDP4_DIR  0x00000100 /* Direction of SDP4 0=in 1=out */
#define E1000_CTRL_EXT_SDP5_DIR  0x00000200 /* Direction of SDP5 0=in 1=out */
#define E1000_CTRL_EXT_SDP6_DIR  0x00000400 /* Direction of SDP6 0=in 1=out */
#define E1000_CTRL_EXT_SDP7_DIR  0x00000800 /* Direction of SDP7 0=in 1=out */
#define E1000_CTRL_EXT_ASDCHK    0x00001000 /* Initiate an ASD sequence */
#define E1000_CTRL_EXT_EE_RST    0x00002000 /* Reinitialize from EEPROM */
#define E1000_CTRL_EXT_IPS       0x00004000 /* Invert Power State */
#define E1000_CTRL_EXT_SPD_BYPS  0x00008000 /* Speed Select Bypass */
#define E1000_CTRL_EXT_RO_DIS    0x00020000 /* Relaxed Ordering disable */
#define E1000_CTRL_EXT_LINK_MODE_MASK 0x00C00000
#define E1000_CTRL_EXT_LINK_MODE_GMII 0x00000000
#define E1000_CTRL_EXT_LINK_MODE_TBI  0x00C00000
#define E1000_CTRL_EXT_LINK_MODE_KMRN 0x00000000
#define E1000_CTRL_EXT_LINK_MODE_PCIE_SERDES  0x00C00000
#define E1000_CTRL_EXT_LINK_MODE_1000BASE_KX  0x00400000
#define E1000_CTRL_EXT_LINK_MODE_SGMII   0x00800000
#define E1000_CTRL_EXT_WR_WMARK_MASK  0x03000000
#define E1000_CTRL_EXT_WR_WMARK_256   0x00000000
#define E1000_CTRL_EXT_WR_WMARK_320   0x01000000
#define E1000_CTRL_EXT_WR_WMARK_384   0x02000000
#define E1000_CTRL_EXT_WR_WMARK_448   0x03000000
#define E1000_CTRL_EXT_EXT_VLAN       0x04000000
#define E1000_CTRL_EXT_DRV_LOAD       0x10000000 /* Driver loaded bit for FW */
#define E1000_CTRL_EXT_IAME           0x08000000 /* Interrupt acknowledge Auto-mask */
#define E1000_CTRL_EXT_INT_TIMER_CLR  0x20000000 /* Clear Interrupt timers after IMS clear */
#define E1000_CRTL_EXT_PB_PAREN       0x01000000 /* packet buffer parity error detection enabled */
#define E1000_CTRL_EXT_DF_PAREN       0x02000000 /* descriptor FIFO parity error detection enable */
#define E1000_CTRL_EXT_GHOST_PAREN    0x40000000

/* MDI Control */
#define E1000_MDIC_DATA_MASK 0x0000FFFF
#define E1000_MDIC_REG_MASK  0x001F0000
#define E1000_MDIC_REG_SHIFT 16
#define E1000_MDIC_PHY_MASK  0x03E00000
#define E1000_MDIC_PHY_SHIFT 21
#define E1000_MDIC_OP_WRITE  0x04000000
#define E1000_MDIC_OP_READ   0x08000000
#define E1000_MDIC_READY     0x10000000
#define E1000_MDIC_INT_EN    0x20000000
#define E1000_MDIC_ERROR     0x40000000
#define E1000_MDIC_DEST      0x80000000

#define E1000_KUMCTRLSTA_MASK           0x0000FFFF
#define E1000_KUMCTRLSTA_OFFSET         0x001F0000
#define E1000_KUMCTRLSTA_OFFSET_SHIFT   16
#define E1000_KUMCTRLSTA_REN            0x00200000

#define E1000_KUMCTRLSTA_OFFSET_FIFO_CTRL      0x00000000
#define E1000_KUMCTRLSTA_OFFSET_CTRL           0x00000001
#define E1000_KUMCTRLSTA_OFFSET_INB_CTRL       0x00000002
#define E1000_KUMCTRLSTA_OFFSET_DIAG           0x00000003
#define E1000_KUMCTRLSTA_OFFSET_TIMEOUTS       0x00000004
#define E1000_KUMCTRLSTA_OFFSET_INB_PARAM      0x00000009
#define E1000_KUMCTRLSTA_OFFSET_HD_CTRL        0x00000010
#define E1000_KUMCTRLSTA_OFFSET_M2P_SERDES     0x0000001E
#define E1000_KUMCTRLSTA_OFFSET_M2P_MODES      0x0000001F

/* FIFO Control */
#define E1000_KUMCTRLSTA_FIFO_CTRL_RX_BYPASS   0x00000008
#define E1000_KUMCTRLSTA_FIFO_CTRL_TX_BYPASS   0x00000800

/* In-Band Control */
#define E1000_KUMCTRLSTA_INB_CTRL_LINK_STATUS_TX_TIMEOUT_DEFAULT    0x00000500
#define E1000_KUMCTRLSTA_INB_CTRL_DIS_PADDING  0x00000010

/* Half-Duplex Control */
#define E1000_KUMCTRLSTA_HD_CTRL_10_100_DEFAULT 0x00000004
#define E1000_KUMCTRLSTA_HD_CTRL_1000_DEFAULT  0x00000000

#define E1000_KUMCTRLSTA_OFFSET_K0S_CTRL       0x0000001E

#define E1000_KUMCTRLSTA_DIAG_FELPBK           0x2000
#define E1000_KUMCTRLSTA_DIAG_NELPBK           0x1000

#define E1000_KUMCTRLSTA_K0S_100_EN            0x2000
#define E1000_KUMCTRLSTA_K0S_GBE_EN            0x1000
#define E1000_KUMCTRLSTA_K0S_ENTRY_LATENCY_MASK   0x0003

#define E1000_KABGTXD_BGSQLBIAS                0x00050000

#define E1000_PHY_CTRL_SPD_EN                  0x00000001
#define E1000_PHY_CTRL_D0A_LPLU                0x00000002
#define E1000_PHY_CTRL_NOND0A_LPLU             0x00000004
#define E1000_PHY_CTRL_NOND0A_GBE_DISABLE      0x00000008
#define E1000_PHY_CTRL_GBE_DISABLE             0x00000040
#define E1000_PHY_CTRL_B2B_EN                  0x00000080
#define E1000_PHY_CTRL_LOOPBACK                0x00004000

/* LED Control */
#define E1000_LEDCTL_LED0_MODE_MASK       0x0000000F
#define E1000_LEDCTL_LED0_MODE_SHIFT      0
#define E1000_LEDCTL_LED0_BLINK_RATE      0x0000020
#define E1000_LEDCTL_LED0_IVRT            0x00000040
#define E1000_LEDCTL_LED0_BLINK           0x00000080
#define E1000_LEDCTL_LED1_MODE_MASK       0x00000F00
#define E1000_LEDCTL_LED1_MODE_SHIFT      8
#define E1000_LEDCTL_LED1_BLINK_RATE      0x0002000
#define E1000_LEDCTL_LED1_IVRT            0x00004000
#define E1000_LEDCTL_LED1_BLINK           0x00008000
#define E1000_LEDCTL_LED2_MODE_MASK       0x000F0000
#define E1000_LEDCTL_LED2_MODE_SHIFT      16
#define E1000_LEDCTL_LED2_BLINK_RATE      0x00200000
#define E1000_LEDCTL_LED2_IVRT            0x00400000
#define E1000_LEDCTL_LED2_BLINK           0x00800000
#define E1000_LEDCTL_LED3_MODE_MASK       0x0F000000
#define E1000_LEDCTL_LED3_MODE_SHIFT      24
#define E1000_LEDCTL_LED3_BLINK_RATE      0x20000000
#define E1000_LEDCTL_LED3_IVRT            0x40000000
#define E1000_LEDCTL_LED3_BLINK           0x80000000

#define E1000_LEDCTL_MODE_LINK_10_1000  0x0
#define E1000_LEDCTL_MODE_LINK_100_1000 0x1
#define E1000_LEDCTL_MODE_LINK_UP       0x2
#define E1000_LEDCTL_MODE_ACTIVITY      0x3
#define E1000_LEDCTL_MODE_LINK_ACTIVITY 0x4
#define E1000_LEDCTL_MODE_LINK_10       0x5
#define E1000_LEDCTL_MODE_LINK_100      0x6
#define E1000_LEDCTL_MODE_LINK_1000     0x7
#define E1000_LEDCTL_MODE_PCIX_MODE     0x8
#define E1000_LEDCTL_MODE_FULL_DUPLEX   0x9
#define E1000_LEDCTL_MODE_COLLISION     0xA
#define E1000_LEDCTL_MODE_BUS_SPEED     0xB
#define E1000_LEDCTL_MODE_BUS_SIZE      0xC
#define E1000_LEDCTL_MODE_PAUSED        0xD
#define E1000_LEDCTL_MODE_LED_ON        0xE
#define E1000_LEDCTL_MODE_LED_OFF       0xF

/* Receive Address */
#define E1000_RAH_AV  0x80000000        /* Receive descriptor valid */

/* Interrupt Cause Read */
#define E1000_ICR_TXDW          0x00000001 /* Transmit desc written back */
#define E1000_ICR_TXQE          0x00000002 /* Transmit Queue empty */
#define E1000_ICR_LSC           0x00000004 /* Link Status Change */
#define E1000_ICR_RXSEQ         0x00000008 /* rx sequence error */
#define E1000_ICR_RXDMT0        0x00000010 /* rx desc min. threshold (0) */
#define E1000_ICR_RXO           0x00000040 /* rx overrun */
#define E1000_ICR_RXT0          0x00000080 /* rx timer intr (ring 0) */
#define E1000_ICR_MDAC          0x00000200 /* MDIO access complete */
#define E1000_ICR_RXCFG         0x00000400 /* RX /c/ ordered set */
#define E1000_ICR_GPI_EN0       0x00000800 /* GP Int 0 */
#define E1000_ICR_GPI_EN1       0x00001000 /* GP Int 1 */
#define E1000_ICR_GPI_EN2       0x00002000 /* GP Int 2 */
#define E1000_ICR_GPI_EN3       0x00004000 /* GP Int 3 */
#define E1000_ICR_TXD_LOW       0x00008000
#define E1000_ICR_SRPD          0x00010000
#define E1000_ICR_ACK           0x00020000 /* Receive Ack frame */
#define E1000_ICR_MNG           0x00040000 /* Manageability event */
#define E1000_ICR_DOCK          0x00080000 /* Dock/Undock */
#define E1000_ICR_INT_ASSERTED  0x80000000 /* If this bit asserted, the driver should claim the interrupt */
#define E1000_ICR_RXD_FIFO_PAR0 0x00100000 /* queue 0 Rx descriptor FIFO parity error */
#define E1000_ICR_TXD_FIFO_PAR0 0x00200000 /* queue 0 Tx descriptor FIFO parity error */
#define E1000_ICR_HOST_ARB_PAR  0x00400000 /* host arb read buffer parity error */
#define E1000_ICR_PB_PAR        0x00800000 /* packet buffer parity error */
#define E1000_ICR_RXD_FIFO_PAR1 0x01000000 /* queue 1 Rx descriptor FIFO parity error */
#define E1000_ICR_TXD_FIFO_PAR1 0x02000000 /* queue 1 Tx descriptor FIFO parity error */
#define E1000_ICR_ALL_PARITY    0x03F00000 /* all parity error bits */
#define E1000_ICR_DSW           0x00000020 /* FW changed the status of DISSW bit in the FWSM */
#define E1000_ICR_PHYINT        0x00001000 /* LAN connected device generates an interrupt */
#define E1000_ICR_EPRST         0x00100000 /* ME hardware reset occurs */
#define E1000_ICR_DRSTA         0x40000000 /* Device Reset Asserted */

/* Interrupt Cause Set */
#define E1000_ICS_TXDW      E1000_ICR_TXDW      /* Transmit desc written back */
#define E1000_ICS_TXQE      E1000_ICR_TXQE      /* Transmit Queue empty */
#define E1000_ICS_LSC       E1000_ICR_LSC       /* Link Status Change */
#define E1000_ICS_RXSEQ     E1000_ICR_RXSEQ     /* rx sequence error */
#define E1000_ICS_RXDMT0    E1000_ICR_RXDMT0    /* rx desc min. threshold */
#define E1000_ICS_RXO       E1000_ICR_RXO       /* rx overrun */
#define E1000_ICS_RXT0      E1000_ICR_RXT0      /* rx timer intr */
#define E1000_ICS_MDAC      E1000_ICR_MDAC      /* MDIO access complete */
#define E1000_ICS_RXCFG     E1000_ICR_RXCFG     /* RX /c/ ordered set */
#define E1000_ICS_GPI_EN0   E1000_ICR_GPI_EN0   /* GP Int 0 */
#define E1000_ICS_GPI_EN1   E1000_ICR_GPI_EN1   /* GP Int 1 */
#define E1000_ICS_GPI_EN2   E1000_ICR_GPI_EN2   /* GP Int 2 */
#define E1000_ICS_GPI_EN3   E1000_ICR_GPI_EN3   /* GP Int 3 */
#define E1000_ICS_TXD_LOW   E1000_ICR_TXD_LOW
#define E1000_ICS_SRPD      E1000_ICR_SRPD
#define E1000_ICS_ACK       E1000_ICR_ACK       /* Receive Ack frame */
#define E1000_ICS_MNG       E1000_ICR_MNG       /* Manageability event */
#define E1000_ICS_DOCK      E1000_ICR_DOCK      /* Dock/Undock */
#define E1000_ICS_RXD_FIFO_PAR0 E1000_ICR_RXD_FIFO_PAR0 /* queue 0 Rx descriptor FIFO parity error */
#define E1000_ICS_TXD_FIFO_PAR0 E1000_ICR_TXD_FIFO_PAR0 /* queue 0 Tx descriptor FIFO parity error */
#define E1000_ICS_HOST_ARB_PAR  E1000_ICR_HOST_ARB_PAR  /* host arb read buffer parity error */
#define E1000_ICS_PB_PAR        E1000_ICR_PB_PAR        /* packet buffer parity error */
#define E1000_ICS_RXD_FIFO_PAR1 E1000_ICR_RXD_FIFO_PAR1 /* queue 1 Rx descriptor FIFO parity error */
#define E1000_ICS_TXD_FIFO_PAR1 E1000_ICR_TXD_FIFO_PAR1 /* queue 1 Tx descriptor FIFO parity error */
#define E1000_ICS_DSW       E1000_ICR_DSW
#define E1000_ICS_PHYINT    E1000_ICR_PHYINT
#define E1000_ICS_EPRST     E1000_ICR_EPRST
#define E1000_ICS_DRSTA     E1000_ICR_DRSTA

/* Interrupt Mask Set */
#define E1000_IMS_TXDW      E1000_ICR_TXDW      /* Transmit desc written back */
#define E1000_IMS_TXQE      E1000_ICR_TXQE      /* Transmit Queue empty */
#define E1000_IMS_LSC       E1000_ICR_LSC       /* Link Status Change */
#define E1000_IMS_RXSEQ     E1000_ICR_RXSEQ     /* rx sequence error */
#define E1000_IMS_RXDMT0    E1000_ICR_RXDMT0    /* rx desc min. threshold */
#define E1000_IMS_RXO       E1000_ICR_RXO       /* rx overrun */
#define E1000_IMS_RXT0      E1000_ICR_RXT0      /* rx timer intr */
#define E1000_IMS_MDAC      E1000_ICR_MDAC      /* MDIO access complete */
#define E1000_IMS_RXCFG     E1000_ICR_RXCFG     /* RX /c/ ordered set */
#define E1000_IMS_GPI_EN0   E1000_ICR_GPI_EN0   /* GP Int 0 */
#define E1000_IMS_GPI_EN1   E1000_ICR_GPI_EN1   /* GP Int 1 */
#define E1000_IMS_GPI_EN2   E1000_ICR_GPI_EN2   /* GP Int 2 */
#define E1000_IMS_GPI_EN3   E1000_ICR_GPI_EN3   /* GP Int 3 */
#define E1000_IMS_TXD_LOW   E1000_ICR_TXD_LOW
#define E1000_IMS_SRPD      E1000_ICR_SRPD
#define E1000_IMS_ACK       E1000_ICR_ACK       /* Receive Ack frame */
#define E1000_IMS_MNG       E1000_ICR_MNG       /* Manageability event */
#define E1000_IMS_DOCK      E1000_ICR_DOCK      /* Dock/Undock */
#define E1000_IMS_RXD_FIFO_PAR0 E1000_ICR_RXD_FIFO_PAR0 /* queue 0 Rx descriptor FIFO parity error */
#define E1000_IMS_TXD_FIFO_PAR0 E1000_ICR_TXD_FIFO_PAR0 /* queue 0 Tx descriptor FIFO parity error */
#define E1000_IMS_HOST_ARB_PAR  E1000_ICR_HOST_ARB_PAR  /* host arb read buffer parity error */
#define E1000_IMS_PB_PAR        E1000_ICR_PB_PAR        /* packet buffer parity error */
#define E1000_IMS_RXD_FIFO_PAR1 E1000_ICR_RXD_FIFO_PAR1 /* queue 1 Rx descriptor FIFO parity error */
#define E1000_IMS_TXD_FIFO_PAR1 E1000_ICR_TXD_FIFO_PAR1 /* queue 1 Tx descriptor FIFO parity error */
#define E1000_IMS_DSW       E1000_ICR_DSW
#define E1000_IMS_PHYINT    E1000_ICR_PHYINT
#define E1000_IMS_EPRST     E1000_ICR_EPRST
#define E1000_IMS_DRSTA     E1000_ICR_DRSTA

/* Interrupt Mask Clear */
#define E1000_IMC_TXDW      E1000_ICR_TXDW      /* Transmit desc written back */
#define E1000_IMC_TXQE      E1000_ICR_TXQE      /* Transmit Queue empty */
#define E1000_IMC_LSC       E1000_ICR_LSC       /* Link Status Change */
#define E1000_IMC_RXSEQ     E1000_ICR_RXSEQ     /* rx sequence error */
#define E1000_IMC_RXDMT0    E1000_ICR_RXDMT0    /* rx desc min. threshold */
#define E1000_IMC_RXO       E1000_ICR_RXO       /* rx overrun */
#define E1000_IMC_RXT0      E1000_ICR_RXT0      /* rx timer intr */
#define E1000_IMC_MDAC      E1000_ICR_MDAC      /* MDIO access complete */
#define E1000_IMC_RXCFG     E1000_ICR_RXCFG     /* RX /c/ ordered set */
#define E1000_IMC_GPI_EN0   E1000_ICR_GPI_EN0   /* GP Int 0 */
#define E1000_IMC_GPI_EN1   E1000_ICR_GPI_EN1   /* GP Int 1 */
#define E1000_IMC_GPI_EN2   E1000_ICR_GPI_EN2   /* GP Int 2 */
#define E1000_IMC_GPI_EN3   E1000_ICR_GPI_EN3   /* GP Int 3 */
#define E1000_IMC_TXD_LOW   E1000_ICR_TXD_LOW
#define E1000_IMC_SRPD      E1000_ICR_SRPD
#define E1000_IMC_ACK       E1000_ICR_ACK       /* Receive Ack frame */
#define E1000_IMC_MNG       E1000_ICR_MNG       /* Manageability event */
#define E1000_IMC_DOCK      E1000_ICR_DOCK      /* Dock/Undock */
#define E1000_IMC_RXD_FIFO_PAR0 E1000_ICR_RXD_FIFO_PAR0 /* queue 0 Rx descriptor FIFO parity error */
#define E1000_IMC_TXD_FIFO_PAR0 E1000_ICR_TXD_FIFO_PAR0 /* queue 0 Tx descriptor FIFO parity error */
#define E1000_IMC_HOST_ARB_PAR  E1000_ICR_HOST_ARB_PAR  /* host arb read buffer parity error */
#define E1000_IMC_PB_PAR        E1000_ICR_PB_PAR        /* packet buffer parity error */
#define E1000_IMC_RXD_FIFO_PAR1 E1000_ICR_RXD_FIFO_PAR1 /* queue 1 Rx descriptor FIFO parity error */
#define E1000_IMC_TXD_FIFO_PAR1 E1000_ICR_TXD_FIFO_PAR1 /* queue 1 Tx descriptor FIFO parity error */
#define E1000_IMC_DSW       E1000_ICR_DSW
#define E1000_IMC_PHYINT    E1000_ICR_PHYINT
#define E1000_IMC_EPRST     E1000_ICR_EPRST
#define E1000_IMC_DRSTA     E1000_ICR_DRSTA

/* Receive Control */
#define E1000_RCTL_RST            0x00000001    /* Software reset */
#define E1000_RCTL_EN             0x00000002    /* enable */
#define E1000_RCTL_SBP            0x00000004    /* store bad packet */
#define E1000_RCTL_UPE            0x00000008    /* unicast promiscuous enable */
#define E1000_RCTL_MPE            0x00000010    /* multicast promiscuous enab */
#define E1000_RCTL_LPE            0x00000020    /* long packet enable */
#define E1000_RCTL_LBM_NO         0x00000000    /* no loopback mode */
#define E1000_RCTL_LBM_MAC        0x00000040    /* MAC loopback mode */
#define E1000_RCTL_LBM_SLP        0x00000080    /* serial link loopback mode */
#define E1000_RCTL_LBM_TCVR       0x000000C0    /* tcvr loopback mode */
#define E1000_RCTL_DTYP_MASK      0x00000C00    /* Descriptor type mask */
#define E1000_RCTL_DTYP_PS        0x00000400    /* Packet Split descriptor */
#define E1000_RCTL_RDMTS_HALF     0x00000000    /* rx desc min threshold size */
#define E1000_RCTL_RDMTS_QUAT     0x00000100    /* rx desc min threshold size */
#define E1000_RCTL_RDMTS_EIGTH    0x00000200    /* rx desc min threshold size */
#define E1000_RCTL_RDMTS_HEX      0x00010000
#define E1000_RCTL_MO_SHIFT       12            /* multicast offset shift */
#define E1000_RCTL_MO_0           0x00000000    /* multicast offset 11:0 */
#define E1000_RCTL_MO_1           0x00001000    /* multicast offset 12:1 */
#define E1000_RCTL_MO_2           0x00002000    /* multicast offset 13:2 */
#define E1000_RCTL_MO_3           0x00003000    /* multicast offset 15:4 */
#define E1000_RCTL_MDR            0x00004000    /* multicast desc ring 0 */
#define E1000_RCTL_BAM            0x00008000    /* broadcast enable */
/* these buffer sizes are valid if E1000_RCTL_BSEX is 0 */
#define E1000_RCTL_SZ_2048        0x00000000    /* rx buffer size 2048 */
#define E1000_RCTL_SZ_1024        0x00010000    /* rx buffer size 1024 */
#define E1000_RCTL_SZ_512         0x00020000    /* rx buffer size 512 */
#define E1000_RCTL_SZ_256         0x00030000    /* rx buffer size 256 */
/* these buffer sizes are valid if E1000_RCTL_BSEX is 1 */
#define E1000_RCTL_SZ_16384       0x00010000    /* rx buffer size 16384 */
#define E1000_RCTL_SZ_8192        0x00020000    /* rx buffer size 8192 */
#define E1000_RCTL_SZ_4096        0x00030000    /* rx buffer size 4096 */
#define E1000_RCTL_VFE            0x00040000    /* vlan filter enable */
#define E1000_RCTL_CFIEN          0x00080000    /* canonical form enable */
#define E1000_RCTL_CFI            0x00100000    /* canonical form indicator */
#define E1000_RCTL_DPF            0x00400000    /* discard pause frames */
#define E1000_RCTL_PMCF           0x00800000    /* pass MAC control frames */
#define E1000_RCTL_BSEX           0x02000000    /* Buffer size extension */
#define E1000_RCTL_SECRC          0x04000000    /* Strip Ethernet CRC */
#define E1000_RCTL_FLXBUF_MASK    0x78000000    /* Flexible buffer size */
#define E1000_RCTL_FLXBUF_SHIFT   27            /* Flexible buffer shift */

/* Use byte values for the following shift parameters
 * Usage:
 *     psrctl |= (((ROUNDUP(value0, 128) >> E1000_PSRCTL_BSIZE0_SHIFT) &
 *                  E1000_PSRCTL_BSIZE0_MASK) |
 *                ((ROUNDUP(value1, 1024) >> E1000_PSRCTL_BSIZE1_SHIFT) &
 *                  E1000_PSRCTL_BSIZE1_MASK) |
 *                ((ROUNDUP(value2, 1024) << E1000_PSRCTL_BSIZE2_SHIFT) &
 *                  E1000_PSRCTL_BSIZE2_MASK) |
 *                ((ROUNDUP(value3, 1024) << E1000_PSRCTL_BSIZE3_SHIFT) |;
 *                  E1000_PSRCTL_BSIZE3_MASK))
 * where value0 = [128..16256],  default=256
 *       value1 = [1024..64512], default=4096
 *       value2 = [0..64512],    default=4096
 *       value3 = [0..64512],    default=0
 */

#define E1000_PSRCTL_BSIZE0_MASK   0x0000007F
#define E1000_PSRCTL_BSIZE1_MASK   0x00003F00
#define E1000_PSRCTL_BSIZE2_MASK   0x003F0000
#define E1000_PSRCTL_BSIZE3_MASK   0x3F000000

#define E1000_PSRCTL_BSIZE0_SHIFT  7            /* Shift _right_ 7 */
#define E1000_PSRCTL_BSIZE1_SHIFT  2            /* Shift _right_ 2 */
#define E1000_PSRCTL_BSIZE2_SHIFT  6            /* Shift _left_ 6 */
#define E1000_PSRCTL_BSIZE3_SHIFT 14            /* Shift _left_ 14 */

/* SW_W_SYNC definitions */
#define E1000_SWFW_EEP_SM     0x0001
#define E1000_SWFW_PHY0_SM    0x0002
#define E1000_SWFW_PHY1_SM    0x0004
#define E1000_SWFW_MAC_CSR_SM 0x0008
#define E1000_SWFW_PHY2_SM    0x0020
#define E1000_SWFW_PHY3_SM    0x0040

/* Receive Descriptor */
#define E1000_RDT_DELAY 0x0000ffff      /* Delay timer (1=1024us) */
#define E1000_RDT_FPDB  0x80000000      /* Flush descriptor block */
#define E1000_RDLEN_LEN 0x0007ff80      /* descriptor length */
#define E1000_RDH_RDH   0x0000ffff      /* receive descriptor head */
#define E1000_RDT_RDT   0x0000ffff      /* receive descriptor tail */

/* Flow Control */
#define E1000_FCRTH_RTH  0x0000FFF8     /* Mask Bits[15:3] for RTH */
#define E1000_FCRTH_XFCE 0x80000000     /* External Flow Control Enable */
#define E1000_FCRTL_RTL  0x0000FFF8     /* Mask Bits[15:3] for RTL */
#define E1000_FCRTL_XONE 0x80000000     /* Enable XON frame transmission */

/* Flow Control Settings */
#define E1000_FC_NONE     0
#define E1000_FC_RX_PAUSE 1
#define E1000_FC_TX_PAUSE 2
#define E1000_FC_FULL     3
#define E1000_FC_DEFAULT  0xFF

/* Header split receive */
#define E1000_RFCTL_ISCSI_DIS           0x00000001
#define E1000_RFCTL_ISCSI_DWC_MASK      0x0000003E
#define E1000_RFCTL_ISCSI_DWC_SHIFT     1
#define E1000_RFCTL_NFSW_DIS            0x00000040
#define E1000_RFCTL_NFSR_DIS            0x00000080
#define E1000_RFCTL_NFS_VER_MASK        0x00000300
#define E1000_RFCTL_NFS_VER_SHIFT       8
#define E1000_RFCTL_IPV6_DIS            0x00000400
#define E1000_RFCTL_IPV6_XSUM_DIS       0x00000800
#define E1000_RFCTL_ACK_DIS             0x00001000
#define E1000_RFCTL_ACKD_DIS            0x00002000
#define E1000_RFCTL_IPFRSP_DIS          0x00004000
#define E1000_RFCTL_EXTEN               0x00008000
#define E1000_RFCTL_IPV6_EX_DIS         0x00010000
#define E1000_RFCTL_NEW_IPV6_EXT_DIS    0x00020000

/* Receive Descriptor Control */
#define E1000_RXDCTL_PTHRESH 0x0000003F /* RXDCTL Prefetch Threshold */
#define E1000_RXDCTL_HTHRESH 0x00003F00 /* RXDCTL Host Threshold */
#define E1000_RXDCTL_WTHRESH 0x003F0000 /* RXDCTL Writeback Threshold */
#define E1000_RXDCTL_THRESH_UNIT_DESC 0x1000000
#define E1000_RXDCTL_QUEUE_ENABLE 0x2000000

#define E1000_EITR_ITR_INT_MASK	0x0000FFFF
/* E1000_EITR_CNT_IGNR is only for 82576 and newer */
#define E1000_EITR_CNT_IGNR	0x80000000 /* Don't reset counters on write */
#define E1000_EITR_INTERVAL	0x00007FFC

/* Transmit Descriptor Control */
#define E1000_TXDCTL_PTHRESH 0x000000FF /* TXDCTL Prefetch Threshold */
#define E1000_TXDCTL_HTHRESH 0x0000FF00 /* TXDCTL Host Threshold */
#define E1000_TXDCTL_WTHRESH 0x00FF0000 /* TXDCTL Writeback Threshold */
#define E1000_TXDCTL_GRAN    0x01000000 /* TXDCTL Granularity */
#define E1000_TXDCTL_LWTHRESH 0xFE000000 /* TXDCTL Low Threshold */
#define E1000_TXDCTL_FULL_TX_DESC_WB 0x01010000 /* GRAN=1, WTHRESH=1 */
#define E1000_TXDCTL_COUNT_DESC 0x00400000 /* Enable the counting of desc.
                                              still to be processed. */
#define E1000_TXDCTL_QUEUE_ENABLE 0x02000000

/* Transmit Configuration Word */
#define E1000_TXCW_FD         0x00000020        /* TXCW full duplex */
#define E1000_TXCW_HD         0x00000040        /* TXCW half duplex */
#define E1000_TXCW_PAUSE      0x00000080        /* TXCW sym pause request */
#define E1000_TXCW_ASM_DIR    0x00000100        /* TXCW astm pause direction */
#define E1000_TXCW_PAUSE_MASK 0x00000180        /* TXCW pause request mask */
#define E1000_TXCW_RF         0x00003000        /* TXCW remote fault */
#define E1000_TXCW_NP         0x00008000        /* TXCW next page */
#define E1000_TXCW_CW         0x0000ffff        /* TxConfigWord mask */
#define E1000_TXCW_TXC        0x40000000        /* Transmit Config control */
#define E1000_TXCW_ANE        0x80000000        /* Auto-neg enable */

/* Receive Configuration Word */
#define E1000_RXCW_CW    0x0000ffff     /* RxConfigWord mask */
#define E1000_RXCW_NC    0x04000000     /* Receive config no carrier */
#define E1000_RXCW_IV    0x08000000     /* Receive config invalid */
#define E1000_RXCW_CC    0x10000000     /* Receive config change */
#define E1000_RXCW_C     0x20000000     /* Receive config */
#define E1000_RXCW_SYNCH 0x40000000     /* Receive config synch */
#define E1000_RXCW_ANC   0x80000000     /* Auto-neg complete */

/* Transmit Control */
#define E1000_TCTL_RST    0x00000001    /* software reset */
#define E1000_TCTL_EN     0x00000002    /* enable tx */
#define E1000_TCTL_BCE    0x00000004    /* busy check enable */
#define E1000_TCTL_PSP    0x00000008    /* pad short packets */
#define E1000_TCTL_CT     0x00000ff0    /* collision threshold */
#define E1000_TCTL_COLD   0x003ff000    /* collision distance */
#define E1000_TCTL_SWXOFF 0x00400000    /* SW Xoff transmission */
#define E1000_TCTL_PBE    0x00800000    /* Packet Burst Enable */
#define E1000_TCTL_RTLC   0x01000000    /* Re-transmit on late collision */
#define E1000_TCTL_NRTU   0x02000000    /* No Re-transmit on underrun */
#define E1000_TCTL_MULR   0x10000000    /* Multiple request support */
/* Extended Transmit Control */
#define E1000_TCTL_EXT_BST_MASK  0x000003FF /* Backoff Slot Time */
#define E1000_TCTL_EXT_GCEX_MASK 0x000FFC00 /* Gigabit Carry Extend Padding */

#define DEFAULT_80003ES2LAN_TCTL_EXT_GCEX   0x00010000

/* Receive Checksum Control */
#define E1000_RXCSUM_PCSS_MASK 0x000000FF   /* Packet Checksum Start */
#define E1000_RXCSUM_IPOFL     0x00000100   /* IPv4 checksum offload */
#define E1000_RXCSUM_TUOFL     0x00000200   /* TCP / UDP checksum offload */
#define E1000_RXCSUM_IPV6OFL   0x00000400   /* IPv6 checksum offload */
#define E1000_RXCSUM_IPPCSE    0x00001000   /* IP payload checksum enable */
#define E1000_RXCSUM_PCSD      0x00002000   /* packet checksum disabled */

/* Context descriptors */
struct e1000_adv_tx_context_desc {
        uint32_t vlan_macip_lens;
        union {
                uint32_t launch_time;
                uint32_t seqnum_seed;
        } u;
        uint32_t type_tucmd_mlhl;
        uint32_t mss_l4len_idx;
};

/* Adv Transmit Descriptor Config Masks */
#define E1000_ADVTXD_DTYP_CTXT	0x00200000 /* Advanced Context Descriptor */
#define E1000_ADVTXD_DTYP_DATA	0x00300000 /* Advanced Data Descriptor */
#define E1000_ADVTXD_DCMD_IFCS	0x02000000 /* Insert FCS (Ethernet CRC) */
#define E1000_ADVTXD_DCMD_DEXT	0x20000000 /* Descriptor extension (1=Adv) */
#define E1000_ADVTXD_DCMD_VLE	0x40000000 /* VLAN pkt enable */
#define E1000_ADVTXD_DCMD_TSE	0x80000000 /* TCP Seg enable */
#define E1000_ADVTXD_PAYLEN_SHIFT	14 /* Adv desc PAYLEN shift */

/* Adv Transmit Descriptor Config Masks */
#define E1000_ADVTXD_MACLEN_SHIFT	9  /* Adv ctxt desc mac len shift */
#define E1000_ADVTXD_VLAN_SHIFT		16  /* Adv ctxt vlan tag shift */
#define E1000_ADVTXD_TUCMD_IPV4		0x00000400  /* IP Packet Type: 1=IPv4 */
#define E1000_ADVTXD_TUCMD_IPV6		0x00000000  /* IP Packet Type: 0=IPv6 */
#define E1000_ADVTXD_TUCMD_L4T_UDP	0x00000000  /* L4 Packet TYPE of UDP */
#define E1000_ADVTXD_TUCMD_L4T_TCP	0x00000800  /* L4 Packet TYPE of TCP */

/* Req requires Markers and CRC */
#define E1000_ADVTXD_L4LEN_SHIFT	8  /* Adv ctxt L4LEN shift */
#define E1000_ADVTXD_MSS_SHIFT		16 /* Adv ctxt MSS shift */

/* Multiple Receive Queue Control */
#define E1000_MRQC_ENABLE_MASK              0x00000003
#define E1000_MRQC_ENABLE_RSS_2Q            0x00000001
#define E1000_MRQC_ENABLE_RSS_INT           0x00000004
#define E1000_MRQC_RSS_FIELD_MASK           0xFFFF0000
#define E1000_MRQC_RSS_FIELD_IPV4_TCP       0x00010000
#define E1000_MRQC_RSS_FIELD_IPV4           0x00020000
#define E1000_MRQC_RSS_FIELD_IPV6_TCP_EX    0x00040000
#define E1000_MRQC_RSS_FIELD_IPV6_EX        0x00080000
#define E1000_MRQC_RSS_FIELD_IPV6           0x00100000
#define E1000_MRQC_RSS_FIELD_IPV6_TCP       0x00200000

/* Definitions for power management and wakeup registers */
/* Wake Up Control */
#define E1000_WUC_APME       0x00000001 /* APM Enable */
#define E1000_WUC_PME_EN     0x00000002 /* PME Enable */
#define E1000_WUC_PME_STATUS 0x00000004 /* PME Status */
#define E1000_WUC_APMPME     0x00000008 /* Assert PME on APM Wakeup */
#define E1000_WUC_SPM        0x80000000 /* Enable SPM */
/* Flexible Host Filter Table */
#define E1000_FHFT(_n)       (0x09000 + ((_n) * 0x100))
/* Ext Flexible Host Filter Table */
#define E1000_FHFT_EXT(_n)  (0x09A00 + ((_n) * 0x100))

/* Wake Up Filter Control */
#define E1000_WUFC_LNKC 0x00000001 /* Link Status Change Wakeup Enable */
#define E1000_WUFC_MAG  0x00000002 /* Magic Packet Wakeup Enable */
#define E1000_WUFC_EX   0x00000004 /* Directed Exact Wakeup Enable */
#define E1000_WUFC_MC   0x00000008 /* Directed Multicast Wakeup Enable */
#define E1000_WUFC_BC   0x00000010 /* Broadcast Wakeup Enable */
#define E1000_WUFC_ARP  0x00000020 /* ARP Request Packet Wakeup Enable */
#define E1000_WUFC_IPV4 0x00000040 /* Directed IPv4 Packet Wakeup Enable */
#define E1000_WUFC_IPV6 0x00000080 /* Directed IPv6 Packet Wakeup Enable */
#define E1000_WUFC_IGNORE_TCO      0x00008000 /* Ignore WakeOn TCO packets */
#define E1000_WUFC_FLX0 0x00010000 /* Flexible Filter 0 Enable */
#define E1000_WUFC_FLX1 0x00020000 /* Flexible Filter 1 Enable */
#define E1000_WUFC_FLX2 0x00040000 /* Flexible Filter 2 Enable */
#define E1000_WUFC_FLX3 0x00080000 /* Flexible Filter 3 Enable */
#define E1000_WUFC_ALL_FILTERS 0x000F00FF /* Mask for all wakeup filters */
#define E1000_WUFC_FLX_OFFSET 16       /* Offset to the Flexible Filters bits */
#define E1000_WUFC_FLX_FILTERS 0x000F0000 /* Mask for the 4 flexible filters */

/* Wake Up Status */
#define E1000_WUS_LNKC 0x00000001 /* Link Status Changed */
#define E1000_WUS_MAG  0x00000002 /* Magic Packet Received */
#define E1000_WUS_EX   0x00000004 /* Directed Exact Received */
#define E1000_WUS_MC   0x00000008 /* Directed Multicast Received */
#define E1000_WUS_BC   0x00000010 /* Broadcast Received */
#define E1000_WUS_ARP  0x00000020 /* ARP Request Packet Received */
#define E1000_WUS_IPV4 0x00000040 /* Directed IPv4 Packet Wakeup Received */
#define E1000_WUS_IPV6 0x00000080 /* Directed IPv6 Packet Wakeup Received */
#define E1000_WUS_FLX0 0x00010000 /* Flexible Filter 0 Match */
#define E1000_WUS_FLX1 0x00020000 /* Flexible Filter 1 Match */
#define E1000_WUS_FLX2 0x00040000 /* Flexible Filter 2 Match */
#define E1000_WUS_FLX3 0x00080000 /* Flexible Filter 3 Match */
#define E1000_WUS_FLX_FILTERS 0x000F0000 /* Mask for the 4 flexible filters */

/* TRAC0 bits */
#define E1000_TARC0_CB_MULTIQ_2_REQ     (1 << 29)
#define E1000_TARC0_CB_MULTIQ_3_REQ     (1 << 28 | 1 << 29)

/* Management Control */
#define E1000_MANC_SMBUS_EN      0x00000001 /* SMBus Enabled - RO */
#define E1000_MANC_ASF_EN        0x00000002 /* ASF Enabled - RO */
#define E1000_MANC_R_ON_FORCE    0x00000004 /* Reset on Force TCO - RO */
#define E1000_MANC_RMCP_EN       0x00000100 /* Enable RCMP 026Fh Filtering */
#define E1000_MANC_0298_EN       0x00000200 /* Enable RCMP 0298h Filtering */
#define E1000_MANC_IPV4_EN       0x00000400 /* Enable IPv4 */
#define E1000_MANC_IPV6_EN       0x00000800 /* Enable IPv6 */
#define E1000_MANC_SNAP_EN       0x00001000 /* Accept LLC/SNAP */
#define E1000_MANC_ARP_EN        0x00002000 /* Enable ARP Request Filtering */
#define E1000_MANC_NEIGHBOR_EN   0x00004000 /* Enable Neighbor Discovery
                                             * Filtering */
#define E1000_MANC_ARP_RES_EN    0x00008000 /* Enable ARP response Filtering */
#define E1000_MANC_TCO_RESET     0x00010000 /* TCO Reset Occurred */
#define E1000_MANC_RCV_TCO_EN    0x00020000 /* Receive TCO Packets Enabled */
#define E1000_MANC_REPORT_STATUS 0x00040000 /* Status Reporting Enabled */
#define E1000_MANC_RCV_ALL       0x00080000 /* Receive All Enabled */
#define E1000_MANC_BLK_PHY_RST_ON_IDE   0x00040000 /* Block phy resets */
#define E1000_MANC_EN_MAC_ADDR_FILTER   0x00100000 /* Enable MAC address
                                                    * filtering */
#define E1000_MANC_EN_MNG2HOST   0x00200000 /* Enable MNG packets to host
                                             * memory */
#define E1000_MANC_EN_IP_ADDR_FILTER    0x00400000 /* Enable IP address
                                                    * filtering */
#define E1000_MANC_EN_XSUM_FILTER   0x00800000 /* Enable checksum filtering */
#define E1000_MANC_BR_EN         0x01000000 /* Enable broadcast filtering */
#define E1000_MANC_SMB_REQ       0x01000000 /* SMBus Request */
#define E1000_MANC_SMB_GNT       0x02000000 /* SMBus Grant */
#define E1000_MANC_SMB_CLK_IN    0x04000000 /* SMBus Clock In */
#define E1000_MANC_SMB_DATA_IN   0x08000000 /* SMBus Data In */
#define E1000_MANC_SMB_DATA_OUT  0x10000000 /* SMBus Data Out */
#define E1000_MANC_SMB_CLK_OUT   0x20000000 /* SMBus Clock Out */
#define E1000_MANC_EN_BMC2NET    0x20000000 /* MC <-> network traffic */

#define E1000_MANC_SMB_DATA_OUT_SHIFT  28 /* SMBus Data Out Shift */
#define E1000_MANC_SMB_CLK_OUT_SHIFT   29 /* SMBus Clock Out Shift */

/* SW Semaphore Register */
#define E1000_SWSM_SMBI         0x00000001 /* Driver Semaphore bit */
#define E1000_SWSM_SWESMBI      0x00000002 /* FW Semaphore bit */
#define E1000_SWSM_WMNG         0x00000004 /* Wake MNG Clock */
#define E1000_SWSM_DRV_LOAD     0x00000008 /* Driver Loaded Bit */
/* Host to ME */
#define E1000_H2ME_ULP              0x00000800 /* ULP Indication Bit */
#define E1000_H2ME_ENFORCE_SETTINGS 0x00001000 /* Enforce Settings */

/* FW Semaphore Register */
#define E1000_FWSM_MODE_MASK    0x0000000E /* FW mode */
#define E1000_FWSM_MODE_SHIFT            1
#define E1000_FWSM_ULP_CFG_DONE 0x00000400 /* Low power cfg done */
#define E1000_FWSM_FW_VALID     0x00008000 /* FW established a valid mode */

#define E1000_FWSM_RSPCIPHY        0x00000040 /* Reset PHY on PCI reset */
#define E1000_FWSM_DISSW           0x10000000 /* FW disable SW Write Access */
#define E1000_FWSM_SKUSEL_MASK     0x60000000 /* LAN SKU select */
#define E1000_FWSM_SKUEL_SHIFT     29
#define E1000_FWSM_SKUSEL_EMB      0x0 /* Embedded SKU */
#define E1000_FWSM_SKUSEL_CONS     0x1 /* Consumer SKU */
#define E1000_FWSM_SKUSEL_PERF_100 0x2 /* Perf & Corp 10/100 SKU */
#define E1000_FWSM_SKUSEL_PERF_GBE 0x3 /* Perf & Copr GbE SKU */

/* FFLT Debug Register */
#define E1000_FFLT_DBG_INVC     0x00100000 /* Invalid /C/ code handling */

typedef enum {
    em_mng_mode_none     = 0,
    em_mng_mode_asf,
    em_mng_mode_pt,
    em_mng_mode_ipmi,
    em_mng_mode_host_interface_only
} em_mng_mode;

/* Host Interface Control Register */
#define E1000_HICR_EN           0x00000001  /* Enable Bit - RO */
#define E1000_HICR_C            0x00000002  /* Driver sets this bit when done
                                             * to put command in RAM */
#define E1000_HICR_SV           0x00000004  /* Status Validity */
#define E1000_HICR_FWR          0x00000080  /* FW reset. Set by the Host */

/* Host Interface Command Interface - Address range 0x8800-0x8EFF */
#define E1000_HI_MAX_DATA_LENGTH         252 /* Host Interface data length */
#define E1000_HI_MAX_BLOCK_BYTE_LENGTH  1792 /* Number of bytes in range */
#define E1000_HI_MAX_BLOCK_DWORD_LENGTH  448 /* Number of dwords in range */
#define E1000_HI_COMMAND_TIMEOUT         500 /* Time in ms to process HI command */

struct em_host_command_header {
    uint8_t command_id;
    uint8_t command_length;
    uint8_t command_options;   /* I/F bits for command, status for return */
    uint8_t checksum;
};
struct em_host_command_info {
    struct em_host_command_header command_header;  /* Command Head/Command Result Head has 4 bytes */
    uint8_t command_data[E1000_HI_MAX_DATA_LENGTH];   /* Command data can length 0..252 */
};

/* Host SMB register #0 */
#define E1000_HSMC0R_CLKIN      0x00000001  /* SMB Clock in */
#define E1000_HSMC0R_DATAIN     0x00000002  /* SMB Data in */
#define E1000_HSMC0R_DATAOUT    0x00000004  /* SMB Data out */
#define E1000_HSMC0R_CLKOUT     0x00000008  /* SMB Clock out */

/* Host SMB register #1 */
#define E1000_HSMC1R_CLKIN      E1000_HSMC0R_CLKIN
#define E1000_HSMC1R_DATAIN     E1000_HSMC0R_DATAIN
#define E1000_HSMC1R_DATAOUT    E1000_HSMC0R_DATAOUT
#define E1000_HSMC1R_CLKOUT     E1000_HSMC0R_CLKOUT

/* FW Status Register */
#define E1000_FWSTS_FWS_MASK    0x000000FF  /* FW Status */

/* Wake Up Packet Length */
#define E1000_WUPL_LENGTH_MASK 0x0FFF   /* Only the lower 12 bits are valid */

#define E1000_MDALIGN          4096

#define E1000_MDICNFG_EXT_MDIO    0x80000000      /* MDI ext/int destination */ 
#define E1000_MDICNFG_COM_MDIO    0x40000000      /* MDI shared w/ lan 0 */ 
#define E1000_MDICNFG_PHY_MASK    0x03E00000 
#define E1000_MDICNFG_PHY_SHIFT   21   

/* I350 EEE defines */
#define E1000_IPCNFG_EEE_1G_AN    0x00000008 /* IPCNFG EEE Ena 1G AN */
#define E1000_IPCNFG_EEE_100M_AN  0x00000004 /* IPCNFG EEE Ena 100M AN */
#define E1000_EEER_TX_LPI_EN      0x00010000 /* EEER Tx LPI Enable */
#define E1000_EEER_RX_LPI_EN      0x00020000 /* EEER Rx LPI Enable */
#define E1000_EEER_LPI_FC         0x00040000 /* EEER Ena on Flow Cntrl */
/* EEE status */
#define E1000_EEER_EEE_NEG        0x20000000 /* EEE capability nego */
#define E1000_EEER_RX_LPI_STATUS  0x40000000 /* Rx in LPI state */
#define E1000_EEER_TX_LPI_STATUS  0x80000000 /* Tx in LPI state */

/* PCI-Ex registers*/

/* PCI-Ex Control Register */
#define E1000_GCR_RXD_NO_SNOOP          0x00000001
#define E1000_GCR_RXDSCW_NO_SNOOP       0x00000002
#define E1000_GCR_RXDSCR_NO_SNOOP       0x00000004
#define E1000_GCR_TXD_NO_SNOOP          0x00000008
#define E1000_GCR_TXDSCW_NO_SNOOP       0x00000010
#define E1000_GCR_TXDSCR_NO_SNOOP       0x00000020

#define E1000_GCR_CMPL_TMOUT_MASK       0x0000F000
#define E1000_GCR_CMPL_TMOUT_10ms       0x00001000
#define E1000_GCR_CMPL_TMOUT_RESEND     0x00010000
#define E1000_GCR_CAP_VER2              0x00040000

#define PCI_EX_NO_SNOOP_ALL (E1000_GCR_RXD_NO_SNOOP         | \
                             E1000_GCR_RXDSCW_NO_SNOOP      | \
                             E1000_GCR_RXDSCR_NO_SNOOP      | \
                             E1000_GCR_TXD_NO_SNOOP         | \
                             E1000_GCR_TXDSCW_NO_SNOOP      | \
                             E1000_GCR_TXDSCR_NO_SNOOP)

#define PCI_EX_82566_SNOOP_ALL PCI_EX_NO_SNOOP_ALL

#define E1000_GCR_L1_ACT_WITHOUT_L0S_RX 0x08000000
/* Function Active and Power State to MNG */
#define E1000_FACTPS_FUNC0_POWER_STATE_MASK         0x00000003
#define E1000_FACTPS_LAN0_VALID                     0x00000004
#define E1000_FACTPS_FUNC0_AUX_EN                   0x00000008
#define E1000_FACTPS_FUNC1_POWER_STATE_MASK         0x000000C0
#define E1000_FACTPS_FUNC1_POWER_STATE_SHIFT        6
#define E1000_FACTPS_LAN1_VALID                     0x00000100
#define E1000_FACTPS_FUNC1_AUX_EN                   0x00000200
#define E1000_FACTPS_FUNC2_POWER_STATE_MASK         0x00003000
#define E1000_FACTPS_FUNC2_POWER_STATE_SHIFT        12
#define E1000_FACTPS_IDE_ENABLE                     0x00004000
#define E1000_FACTPS_FUNC2_AUX_EN                   0x00008000
#define E1000_FACTPS_FUNC3_POWER_STATE_MASK         0x000C0000
#define E1000_FACTPS_FUNC3_POWER_STATE_SHIFT        18
#define E1000_FACTPS_SP_ENABLE                      0x00100000
#define E1000_FACTPS_FUNC3_AUX_EN                   0x00200000
#define E1000_FACTPS_FUNC4_POWER_STATE_MASK         0x03000000
#define E1000_FACTPS_FUNC4_POWER_STATE_SHIFT        24
#define E1000_FACTPS_IPMI_ENABLE                    0x04000000
#define E1000_FACTPS_FUNC4_AUX_EN                   0x08000000
#define E1000_FACTPS_MNGCG                          0x20000000
#define E1000_FACTPS_LAN_FUNC_SEL                   0x40000000
#define E1000_FACTPS_PM_STATE_CHANGED               0x80000000

/* IVAR0 bit definitions */
#define E1000_IVAR_VALID	0x80

/* GPIE bit definitions */
#define E1000_GPIE_NSICR	0x00000001
#define E1000_GPIE_MSIX_MODE	0x00000010
#define E1000_GPIE_EIAME	0x40000000
#define E1000_GPIE_PBA		0x80000000

/* MRQC bit definitions */
#define E1000_MRQC_ENABLE_RSS_4Q		0x00000002
#define E1000_MRQC_ENABLE_VMDQ			0x00000003
#define E1000_MRQC_ENABLE_VMDQ_RSS_2Q		0x00000005
#define E1000_MRQC_RSS_FIELD_IPV4_UDP		0x00400000
#define E1000_MRQC_RSS_FIELD_IPV6_UDP		0x00800000
#define E1000_MRQC_RSS_FIELD_IPV6_UDP_EX	0x01000000
#define E1000_MRQC_ENABLE_RSS_8Q		0x00000002

/* SRRCTL bit definitions */
#define E1000_SRRCTL_BSIZEPKT_SHIFT		10 /* Shift _right_ */
#define E1000_SRRCTL_BSIZEHDRSIZE_MASK		0x00000F00
#define E1000_SRRCTL_BSIZEHDRSIZE_SHIFT		2  /* Shift _left_ */
#define E1000_SRRCTL_DESCTYPE_LEGACY		0x00000000
#define E1000_SRRCTL_DESCTYPE_ADV_ONEBUF	0x02000000
#define E1000_SRRCTL_DESCTYPE_HDR_SPLIT		0x04000000
#define E1000_SRRCTL_DESCTYPE_HDR_SPLIT_ALWAYS	0x0A000000
#define E1000_SRRCTL_DESCTYPE_HDR_REPLICATION	0x06000000
#define E1000_SRRCTL_DESCTYPE_HDR_REPLICATION_LARGE_PKT 0x08000000
#define E1000_SRRCTL_DESCTYPE_MASK		0x0E000000
#define E1000_SRRCTL_TIMESTAMP			0x40000000
#define E1000_SRRCTL_DROP_EN			0x80000000

/* WUFC bit definitions */
#define E1000_WUFC_FLX(_n)			(1 << (16 + _n))
#define E1000_WUFC_FLEX_HQ			(1 << 14)

/* PCI-Ex Config Space */
#define PCI_EX_LINK_STATUS           0x12
#define PCI_EX_LINK_WIDTH_MASK       0x3F0
#define PCI_EX_LINK_WIDTH_SHIFT      4

#define PCI_EX_DEVICE_CONTROL2       0x28
#define PCI_EX_DEVICE_CONTROL2_16ms  0x0005

/* EEPROM Commands - Microwire */
#define EEPROM_READ_OPCODE_MICROWIRE  0x6  /* EEPROM read opcode */
#define EEPROM_WRITE_OPCODE_MICROWIRE 0x5  /* EEPROM write opcode */
#define EEPROM_ERASE_OPCODE_MICROWIRE 0x7  /* EEPROM erase opcode */
#define EEPROM_EWEN_OPCODE_MICROWIRE  0x13 /* EEPROM erase/write enable */
#define EEPROM_EWDS_OPCODE_MICROWIRE  0x10 /* EEPROM erase/write disable */

/* EEPROM Commands - SPI */
#define EEPROM_MAX_RETRY_SPI        5000 /* Max wait of 5ms, for RDY signal */
#define EEPROM_READ_OPCODE_SPI      0x03  /* EEPROM read opcode */
#define EEPROM_WRITE_OPCODE_SPI     0x02  /* EEPROM write opcode */
#define EEPROM_A8_OPCODE_SPI        0x08  /* opcode bit-3 = address bit-8 */
#define EEPROM_WREN_OPCODE_SPI      0x06  /* EEPROM set Write Enable latch */
#define EEPROM_WRDI_OPCODE_SPI      0x04  /* EEPROM reset Write Enable latch */
#define EEPROM_RDSR_OPCODE_SPI      0x05  /* EEPROM read Status register */
#define EEPROM_WRSR_OPCODE_SPI      0x01  /* EEPROM write Status register */
#define EEPROM_ERASE4K_OPCODE_SPI   0x20  /* EEPROM ERASE 4KB */
#define EEPROM_ERASE64K_OPCODE_SPI  0xD8  /* EEPROM ERASE 64KB */
#define EEPROM_ERASE256_OPCODE_SPI  0xDB  /* EEPROM ERASE 256B */

/* EEPROM Size definitions */
#define EEPROM_WORD_SIZE_SHIFT  6
#define EEPROM_WORD_SIZE_SHIFT_MAX 14
#define EEPROM_SIZE_SHIFT       10
#define EEPROM_SIZE_MASK        0x1C00

/* EEPROM Word Offsets */
#define EEPROM_MAC_ADDR_WORD0         0x0000
#define EEPROM_MAC_ADDR_WORD1         0x0001
#define EEPROM_MAC_ADDR_WORD2         0x0002
#define EEPROM_COMPAT                 0x0003
#define EEPROM_ID_LED_SETTINGS        0x0004
#define EEPROM_VERSION                0x0005
#define EEPROM_SERDES_AMPLITUDE       0x0006 /* For SERDES output amplitude adjustment. */
#define EEPROM_PHY_CLASS_WORD         0x0007
#define EEPROM_INIT_CONTROL1_REG      0x000A
#define EEPROM_INIT_CONTROL2_REG      0x000F
#define EEPROM_SWDEF_PINS_CTRL_PORT_1 0x0010
#define EEPROM_INIT_CONTROL4_REG      0x0013
#define EEPROM_INIT_CONTROL3_PORT_B   0x0014
#define EEPROM_INIT_3GIO_3            0x001A
#define EEPROM_LED_1_CFG              0x001C
#define EEPROM_LED_0_2_CFG            0x001F
#define EEPROM_SWDEF_PINS_CTRL_PORT_0 0x0020
#define EEPROM_INIT_CONTROL3_PORT_A   0x0024
#define EEPROM_CFG                    0x0012
#define EEPROM_FLASH_VERSION          0x0032
#define EEPROM_CHECKSUM_REG           0x003F

#define EEPROM_COMPAT_VALID_CSUM      0x0001
#define EEPROM_FUTURE_INIT_WORD1      0x0019
#define EEPROM_FUTURE_INIT_WORD1_VALID_CSUM     0x0040

#define E1000_NVM_CFG_DONE_PORT_0  0x040000 /* MNG config cycle done */
#define E1000_NVM_CFG_DONE_PORT_1  0x080000 /* ...for second port */
#define E1000_NVM_CFG_DONE_PORT_2  0x100000 /* ...for third port */
#define E1000_NVM_CFG_DONE_PORT_3  0x200000 /* ...for fourth port */

#define NVM_82580_LAN_FUNC_OFFSET(a) (a ? (0x40 + (0x40 * a)) : 0)

/* Mask bits for fields in Word 0x24 of the NVM */
#define NVM_WORD24_COM_MDIO         0x0008 /* MDIO interface shared */
#define NVM_WORD24_EXT_MDIO         0x0004 /* MDIO accesses routed external */

/* Word definitions for ID LED Settings */
#define ID_LED_RESERVED_0000 0x0000
#define ID_LED_RESERVED_FFFF 0xFFFF
#define ID_LED_RESERVED_82573  0xF746
#define ID_LED_DEFAULT_82573   0x1811
#define ID_LED_DEFAULT       ((ID_LED_OFF1_ON2 << 12) | \
                              (ID_LED_OFF1_OFF2 << 8) | \
                              (ID_LED_DEF1_DEF2 << 4) | \
                              (ID_LED_DEF1_DEF2))
#define ID_LED_DEFAULT_ICH8LAN  ((ID_LED_DEF1_DEF2 << 12) | \
                                 (ID_LED_DEF1_OFF2 <<  8) | \
                                 (ID_LED_DEF1_ON2  <<  4) | \
                                 (ID_LED_DEF1_DEF2))
#define ID_LED_DEF1_DEF2     0x1
#define ID_LED_DEF1_ON2      0x2
#define ID_LED_DEF1_OFF2     0x3
#define ID_LED_ON1_DEF2      0x4
#define ID_LED_ON1_ON2       0x5
#define ID_LED_ON1_OFF2      0x6
#define ID_LED_OFF1_DEF2     0x7
#define ID_LED_OFF1_ON2      0x8
#define ID_LED_OFF1_OFF2     0x9

#define IGP_ACTIVITY_LED_MASK   0xFFFFF0FF
#define IGP_ACTIVITY_LED_ENABLE 0x0300
#define IGP_LED3_MODE           0x07000000

/* Mask bits for SERDES amplitude adjustment in Word 6 of the EEPROM */
#define EEPROM_SERDES_AMPLITUDE_MASK  0x000F

/* Mask bit for PHY class in Word 7 of the EEPROM */
#define EEPROM_PHY_CLASS_A   0x8000

/* Mask bits for fields in Word 0x0a of the EEPROM */
#define EEPROM_WORD0A_ILOS   0x0010
#define EEPROM_WORD0A_SWDPIO 0x01E0
#define EEPROM_WORD0A_LRST   0x0200
#define EEPROM_WORD0A_FD     0x0400
#define EEPROM_WORD0A_66MHZ  0x0800

/* Mask bits for fields in Word 0x0f of the EEPROM */
#define EEPROM_WORD0F_PAUSE_MASK 0x3000
#define EEPROM_WORD0F_PAUSE      0x1000
#define EEPROM_WORD0F_ASM_DIR    0x2000
#define EEPROM_WORD0F_ANE        0x0800
#define EEPROM_WORD0F_SWPDIO_EXT 0x00F0
#define EEPROM_WORD0F_LPLU       0x0001

/* Mask bits for fields in Word 0x10/0x20 of the EEPROM */
#define EEPROM_WORD1020_GIGA_DISABLE         0x0010
#define EEPROM_WORD1020_GIGA_DISABLE_NON_D0A 0x0008

/* Mask bits for fields in Word 0x1a of the EEPROM */
#define EEPROM_WORD1A_ASPM_MASK  0x000C

/* For checksumming, the sum of all words in the EEPROM should equal 0xBABA. */
#define EEPROM_SUM 0xBABA

/* EEPROM Map defines (WORD OFFSETS)*/
#define EEPROM_NODE_ADDRESS_BYTE_0 0
#define EEPROM_PBA_BYTE_1          8

#define EEPROM_RESERVED_WORD          0xFFFF

/* EEPROM Map Sizes (Byte Counts) */
#define PBA_SIZE 4

/* Collision related configuration parameters */
#define E1000_COLLISION_THRESHOLD       15
#define E1000_CT_SHIFT                  4
/* Collision distance is a 0-based value that applies to
 * half-duplex-capable hardware only. */
#define E1000_COLLISION_DISTANCE        63
#define E1000_COLLISION_DISTANCE_82542  64
#define E1000_FDX_COLLISION_DISTANCE    E1000_COLLISION_DISTANCE
#define E1000_HDX_COLLISION_DISTANCE    E1000_COLLISION_DISTANCE
#define E1000_COLD_SHIFT                12

/* Number of Transmit and Receive Descriptors must be a multiple of 8 */
#define REQ_TX_DESCRIPTOR_MULTIPLE  8
#define REQ_RX_DESCRIPTOR_MULTIPLE  8

/* Default values for the transmit IPG register */
#define DEFAULT_82542_TIPG_IPGT        10
#define DEFAULT_82543_TIPG_IPGT_FIBER  9
#define DEFAULT_82543_TIPG_IPGT_COPPER 8

#define E1000_TIPG_IPGT_MASK  0x000003FF
#define E1000_TIPG_IPGR1_MASK 0x000FFC00
#define E1000_TIPG_IPGR2_MASK 0x3FF00000

#define DEFAULT_82542_TIPG_IPGR1 2
#define DEFAULT_82543_TIPG_IPGR1 8
#define E1000_TIPG_IPGR1_SHIFT  10

#define DEFAULT_82542_TIPG_IPGR2 10
#define DEFAULT_82543_TIPG_IPGR2 6
#define DEFAULT_80003ES2LAN_TIPG_IPGR2 7
#define E1000_TIPG_IPGR2_SHIFT  20

#define DEFAULT_80003ES2LAN_TIPG_IPGT_10_100 0x00000009
#define DEFAULT_80003ES2LAN_TIPG_IPGT_1000   0x00000008
#define E1000_TXDMAC_DPP 0x00000001

/* Adaptive IFS defines */
#define TX_THRESHOLD_START     8
#define TX_THRESHOLD_INCREMENT 10
#define TX_THRESHOLD_DECREMENT 1
#define TX_THRESHOLD_STOP      190
#define TX_THRESHOLD_DISABLE   0
#define TX_THRESHOLD_TIMER_MS  10000
#define MIN_NUM_XMITS          1000
#define IFS_MAX                80
#define IFS_STEP               10
#define IFS_MIN                40
#define IFS_RATIO              4

/* Extended Configuration Control and Size */
#define E1000_EXTCNF_CTRL_PCIE_WRITE_ENABLE 0x00000001
#define E1000_EXTCNF_CTRL_PHY_WRITE_ENABLE  0x00000002
#define E1000_EXTCNF_CTRL_D_UD_ENABLE       0x00000004
#define E1000_EXTCNF_CTRL_D_UD_LATENCY      0x00000008
#define E1000_EXTCNF_CTRL_D_UD_OWNER        0x00000010
#define E1000_EXTCNF_CTRL_MDIO_SW_OWNERSHIP 0x00000020
#define E1000_EXTCNF_CTRL_MDIO_HW_OWNERSHIP 0x00000040
#define E1000_EXTCNF_CTRL_EXT_CNF_POINTER   0x0FFF0000

#define E1000_EXTCNF_SIZE_EXT_PHY_LENGTH    0x000000FF
#define E1000_EXTCNF_SIZE_EXT_DOCK_LENGTH   0x0000FF00
#define E1000_EXTCNF_SIZE_EXT_PCIE_LENGTH   0x00FF0000
#define E1000_EXTCNF_CTRL_LCD_WRITE_ENABLE  0x00000001
#define E1000_EXTCNF_CTRL_SWFLAG            0x00000020
#define E1000_EXTCNF_CTRL_GATE_PHY_CFG      0x00000080

/* PBA constants */
#define E1000_PBA_8K 0x0008    /* 8KB, default Rx allocation */
#define E1000_PBA_10K 0x000A
#define E1000_PBA_12K 0x000C    /* 12KB, default Rx allocation */
#define E1000_PBA_14K 0x000E    /* 14KB */
#define E1000_PBA_16K 0x0010    /* 16KB, default TX allocation */
#define E1000_PBA_20K 0x0014
#define E1000_PBA_22K 0x0016
#define E1000_PBA_24K 0x0018
#define E1000_PBA_26K 0x001A
#define E1000_PBA_30K 0x001E
#define E1000_PBA_32K 0x0020
#define E1000_PBA_34K 0x0022
#define E1000_PBA_38K 0x0026
#define E1000_PBA_40K 0x0028
#define E1000_PBA_48K 0x0030    /* 48KB, default RX allocation */

#define E1000_PBS_16K E1000_PBA_16K

/* Flow Control Constants */
#define FLOW_CONTROL_ADDRESS_LOW  0x00C28001
#define FLOW_CONTROL_ADDRESS_HIGH 0x00000100
#define FLOW_CONTROL_TYPE         0x8808

/* The historical defaults for the flow control values are given below. */
#define FC_DEFAULT_HI_THRESH        (0x8000)    /* 32KB */
#define FC_DEFAULT_LO_THRESH        (0x4000)    /* 16KB */
#define FC_DEFAULT_TX_TIMER         (0x100)     /* ~130 us */

/* PCIX Config space */
#define PCIX_COMMAND_REGISTER    0xE6
#define PCIX_STATUS_REGISTER_LO  0xE8
#define PCIX_STATUS_REGISTER_HI  0xEA

#define PCIX_COMMAND_MMRBC_MASK      0x000C
#define PCIX_COMMAND_MMRBC_SHIFT     0x2
#define PCIX_STATUS_HI_MMRBC_MASK    0x0060
#define PCIX_STATUS_HI_MMRBC_SHIFT   0x5
#define PCIX_STATUS_HI_MMRBC_4K      0x3
#define PCIX_STATUS_HI_MMRBC_2K      0x2

/* Number of bits required to shift right the "pause" bits from the
 * EEPROM (bits 13:12) to the "pause" (bits 8:7) field in the TXCW register.
 */
#define PAUSE_SHIFT 5

/* Number of bits required to shift left the "SWDPIO" bits from the
 * EEPROM (bits 8:5) to the "SWDPIO" (bits 25:22) field in the CTRL register.
 */
#define SWDPIO_SHIFT 17

/* Number of bits required to shift left the "SWDPIO_EXT" bits from the
 * EEPROM word F (bits 7:4) to the bits 11:8 of The Extended CTRL register.
 */
#define SWDPIO__EXT_SHIFT 4

/* Number of bits required to shift left the "ILOS" bit from the EEPROM
 * (bit 4) to the "ILOS" (bit 7) field in the CTRL register.
 */
#define ILOS_SHIFT  3

#define RECEIVE_BUFFER_ALIGN_SIZE  (256)

/* Number of milliseconds we wait for auto-negotiation to complete */
#define LINK_UP_TIMEOUT             500

/* Number of 100 microseconds we wait for PCI Express master disable */
#define MASTER_DISABLE_TIMEOUT      800
/* Number of milliseconds we wait for Eeprom auto read bit done after MAC reset */
#define AUTO_READ_DONE_TIMEOUT      10
/* Number of milliseconds we wait for PHY configuration done after MAC reset */
#define PHY_CFG_TIMEOUT             100
/* SW Semaphore flag timeout in ms */
#define SW_FLAG_TIMEOUT		1000

#define E1000_TX_BUFFER_SIZE ((uint32_t)1514)

/* The carrier extension symbol, as received by the NIC. */
#define CARRIER_EXTENSION   0x0F

/* TBI_ACCEPT macro definition:
 *
 * This macro requires:
 *      sc = a pointer to struct em_hw
 *      status = the 8 bit status field of the RX descriptor with EOP set
 *      error = the 8 bit error field of the RX descriptor with EOP set
 *      length = the sum of all the length fields of the RX descriptors that
 *               make up the current frame
 *      last_byte = the last byte of the frame DMAed by the hardware
 *      max_frame_length = the maximum frame length we want to accept.
 *      min_frame_length = the minimum frame length we want to accept.
 *
 * This macro is a conditional that should be used in the interrupt
 * handler's Rx processing routine when RxErrors have been detected.
 *
 * Typical use:
 *  ...
 *  if (TBI_ACCEPT) {
 *      accept_frame = TRUE;
 *      em_tbi_adjust_stats(sc, MacAddress);
 *      frame_length--;
 *  } else {
 *      accept_frame = FALSE;
 *  }
 *  ...
 */

#define TBI_ACCEPT(sc, status, errors, length, last_byte) \
    ((sc)->tbi_compatibility_on && \
     (((errors) & E1000_RXD_ERR_FRAME_ERR_MASK) == E1000_RXD_ERR_CE) && \
     ((last_byte) == CARRIER_EXTENSION) && \
     (((status) & E1000_RXD_STAT_VP) ? \
          (((length) > ((sc)->min_frame_size - VLAN_TAG_SIZE)) && \
           ((length) <= ((sc)->max_frame_size + 1))) : \
          (((length) > (sc)->min_frame_size) && \
           ((length) <= ((sc)->max_frame_size + VLAN_TAG_SIZE + 1)))))

/* Structures, enums, and macros for the PHY */

/* Bit definitions for the Management Data IO (MDIO) and Management Data
 * Clock (MDC) pins in the Device Control Register.
 */
#define E1000_CTRL_PHY_RESET_DIR  E1000_CTRL_SWDPIO0
#define E1000_CTRL_PHY_RESET      E1000_CTRL_SWDPIN0
#define E1000_CTRL_MDIO_DIR       E1000_CTRL_SWDPIO2
#define E1000_CTRL_MDIO           E1000_CTRL_SWDPIN2
#define E1000_CTRL_MDC_DIR        E1000_CTRL_SWDPIO3
#define E1000_CTRL_MDC            E1000_CTRL_SWDPIN3
#define E1000_CTRL_PHY_RESET_DIR4 E1000_CTRL_EXT_SDP4_DIR
#define E1000_CTRL_PHY_RESET4     E1000_CTRL_EXT_SDP4_DATA

/* PHY 1000 MII Register/Bit Definitions */
/* PHY Registers defined by IEEE */
#define PHY_CTRL         0x00 /* Control Register */
#define PHY_STATUS       0x01 /* Status Register */
#define PHY_ID1          0x02 /* Phy Id Reg (word 1) */
#define PHY_ID2          0x03 /* Phy Id Reg (word 2) */
#define PHY_AUTONEG_ADV  0x04 /* Autoneg Advertisement */
#define PHY_LP_ABILITY   0x05 /* Link Partner Ability (Base Page) */
#define PHY_AUTONEG_EXP  0x06 /* Autoneg Expansion Reg */
#define PHY_NEXT_PAGE_TX 0x07 /* Next Page TX */
#define PHY_LP_NEXT_PAGE 0x08 /* Link Partner Next Page */
#define PHY_1000T_CTRL   0x09 /* 1000Base-T Control Reg */
#define PHY_1000T_STATUS 0x0A /* 1000Base-T Status Reg */
#define PHY_EXT_STATUS   0x0F /* Extended Status Reg */

#define MAX_PHY_REG_ADDRESS        0x1F  /* 5 bit address bus (0-0x1F) */
#define MAX_PHY_MULTI_PAGE_REG     0xF   /* Registers equal on all pages */

/* M88E1000 Specific Registers */
#define M88E1000_PHY_SPEC_CTRL     0x10  /* PHY Specific Control Register */
#define M88E1000_PHY_SPEC_STATUS   0x11  /* PHY Specific Status Register */
#define M88E1000_INT_ENABLE        0x12  /* Interrupt Enable Register */
#define M88E1000_INT_STATUS        0x13  /* Interrupt Status Register */
#define M88E1000_EXT_PHY_SPEC_CTRL 0x14  /* Extended PHY Specific Control */
#define M88E1000_RX_ERR_CNTR       0x15  /* Receive Error Counter */

#define M88E1000_PHY_EXT_CTRL      0x1A  /* PHY extend control register */
#define M88E1000_PHY_PAGE_SELECT   0x1D  /* Reg 29 for page number setting */
#define M88E1000_PHY_GEN_CONTROL   0x1E  /* Its meaning depends on reg 29 */
#define M88E1000_PHY_VCO_REG_BIT8  0x100 /* Bits 8 & 11 are adjusted for */
#define M88E1000_PHY_VCO_REG_BIT11 0x800    /* improved BER performance */

#define M88E1543_PAGE_ADDR         0x16    /* Page Offset Register */
#define M88E1543_EEE_CTRL_1        0x0
#define M88E1543_EEE_CTRL_1_MS     0x0001  /* EEE Master/Slave */

#define M88E1512_CFG_REG_1         0x0010
#define M88E1512_CFG_REG_2         0x0011
#define M88E1512_CFG_REG_3         0x0007
#define M88E1512_MODE              0x0014

/* BME1000 PHY Specific Control Register */
#define BME1000_PSCR_ENABLE_DOWNSHIFT   0x0800 /* 1 = enable downshift */
#define BM_PHY_PAGE_SELECT                22   /* Page Select for BM */
#define BM_REG_BIAS1                      29
#define BM_REG_BIAS2                      30
#define BM_PORT_CTRL_PAGE		769

#define IGP01E1000_IEEE_REGS_PAGE  0x0000
#define IGP01E1000_IEEE_RESTART_AUTONEG 0x3300
#define IGP01E1000_IEEE_FORCE_GIGA      0x0140

/* IGP01E1000 Specific Registers */
#define IGP01E1000_PHY_PORT_CONFIG 0x10 /* PHY Specific Port Config Register */
#define IGP01E1000_PHY_PORT_STATUS 0x11 /* PHY Specific Status Register */
#define IGP01E1000_PHY_PORT_CTRL   0x12 /* PHY Specific Control Register */
#define IGP01E1000_PHY_LINK_HEALTH 0x13 /* PHY Link Health Register */
#define IGP01E1000_GMII_FIFO       0x14 /* GMII FIFO Register */
#define IGP01E1000_PHY_CHANNEL_QUALITY 0x15 /* PHY Channel Quality Register */
#define IGP02E1000_PHY_POWER_MGMT      0x19
#define IGP01E1000_PHY_PAGE_SELECT     0x1F /* PHY Page Select Core Register */

/* IGP01E1000 AGC Registers - stores the cable length values*/
#define IGP01E1000_PHY_AGC_A        0x1172
#define IGP01E1000_PHY_AGC_B        0x1272
#define IGP01E1000_PHY_AGC_C        0x1472
#define IGP01E1000_PHY_AGC_D        0x1872

/* IGP02E1000 AGC Registers for cable length values */
#define IGP02E1000_PHY_AGC_A        0x11B1
#define IGP02E1000_PHY_AGC_B        0x12B1
#define IGP02E1000_PHY_AGC_C        0x14B1
#define IGP02E1000_PHY_AGC_D        0x18B1

/* IGP01E1000 DSP Reset Register */
#define IGP01E1000_PHY_DSP_RESET   0x1F33
#define IGP01E1000_PHY_DSP_SET     0x1F71
#define IGP01E1000_PHY_DSP_FFE     0x1F35

#define IGP01E1000_PHY_CHANNEL_NUM    4
#define IGP02E1000_PHY_CHANNEL_NUM    4

#define IGP01E1000_PHY_AGC_PARAM_A    0x1171
#define IGP01E1000_PHY_AGC_PARAM_B    0x1271
#define IGP01E1000_PHY_AGC_PARAM_C    0x1471
#define IGP01E1000_PHY_AGC_PARAM_D    0x1871

#define IGP01E1000_PHY_EDAC_MU_INDEX        0xC000
#define IGP01E1000_PHY_EDAC_SIGN_EXT_9_BITS 0x8000

#define IGP01E1000_PHY_ANALOG_TX_STATE      0x2890
#define IGP01E1000_PHY_ANALOG_CLASS_A       0x2000
#define IGP01E1000_PHY_FORCE_ANALOG_ENABLE  0x0004
#define IGP01E1000_PHY_DSP_FFE_CM_CP        0x0069

#define IGP01E1000_PHY_DSP_FFE_DEFAULT      0x002A
/* IGP01E1000 PCS Initialization register - stores the polarity status when
 * speed = 1000 Mbps. */
#define IGP01E1000_PHY_PCS_INIT_REG  0x00B4
#define IGP01E1000_PHY_PCS_CTRL_REG  0x00B5

#define IGP01E1000_ANALOG_REGS_PAGE  0x20C0

/* 82580 specific PHY registers */
#define I82580_ADDR_REG			16
#define I82580_CFG_REG			22
#define I82580_CFG_ASSERT_CRS_ON_TX	(1 << 15)
#define I82580_CFG_ENABLE_DOWNSHIFT	(3 << 10) /* auto downshift 100/10 */
#define I82580_CTRL_REG			23
#define I82580_CTRL_DOWNSHIFT_MASK	(7 << 10)

/* Bits...
 * 15-5: page
 * 4-0: register offset
 */
#define GG82563_PAGE_SHIFT        5
#define GG82563_REG(page, reg)    \
        (((page) << GG82563_PAGE_SHIFT) | ((reg) & MAX_PHY_REG_ADDRESS))
#define GG82563_MIN_ALT_REG       30

/* GG82563 Specific Registers */
#define GG82563_PHY_SPEC_CTRL           \
        GG82563_REG(0, 16) /* PHY Specific Control */
#define GG82563_PHY_SPEC_STATUS         \
        GG82563_REG(0, 17) /* PHY Specific Status */
#define GG82563_PHY_INT_ENABLE          \
        GG82563_REG(0, 18) /* Interrupt Enable */
#define GG82563_PHY_SPEC_STATUS_2       \
        GG82563_REG(0, 19) /* PHY Specific Status 2 */
#define GG82563_PHY_RX_ERR_CNTR         \
        GG82563_REG(0, 21) /* Receive Error Counter */
#define GG82563_PHY_PAGE_SELECT         \
        GG82563_REG(0, 22) /* Page Select */
#define GG82563_PHY_SPEC_CTRL_2         \
        GG82563_REG(0, 26) /* PHY Specific Control 2 */
#define GG82563_PHY_PAGE_SELECT_ALT     \
        GG82563_REG(0, 29) /* Alternate Page Select */
#define GG82563_PHY_TEST_CLK_CTRL       \
        GG82563_REG(0, 30) /* Test Clock Control (use reg. 29 to select) */

#define GG82563_PHY_MAC_SPEC_CTRL       \
        GG82563_REG(2, 21) /* MAC Specific Control Register */
#define GG82563_PHY_MAC_SPEC_CTRL_2     \
        GG82563_REG(2, 26) /* MAC Specific Control 2 */

#define GG82563_PHY_DSP_DISTANCE    \
        GG82563_REG(5, 26) /* DSP Distance */

/* Page 193 - Port Control Registers */
#define GG82563_PHY_KMRN_MODE_CTRL   \
        GG82563_REG(193, 16) /* Kumeran Mode Control */
#define GG82563_PHY_PORT_RESET          \
        GG82563_REG(193, 17) /* Port Reset */
#define GG82563_PHY_REVISION_ID         \
        GG82563_REG(193, 18) /* Revision ID */
#define GG82563_PHY_DEVICE_ID           \
        GG82563_REG(193, 19) /* Device ID */
#define GG82563_PHY_PWR_MGMT_CTRL       \
        GG82563_REG(193, 20) /* Power Management Control */
#define GG82563_PHY_RATE_ADAPT_CTRL     \
        GG82563_REG(193, 25) /* Rate Adaptation Control */

/* Page 194 - KMRN Registers */
#define GG82563_PHY_KMRN_FIFO_CTRL_STAT \
        GG82563_REG(194, 16) /* FIFO's Control/Status */
#define GG82563_PHY_KMRN_CTRL           \
        GG82563_REG(194, 17) /* Control */
#define GG82563_PHY_INBAND_CTRL         \
        GG82563_REG(194, 18) /* Inband Control */
#define GG82563_PHY_KMRN_DIAGNOSTIC     \
        GG82563_REG(194, 19) /* Diagnostic */
#define GG82563_PHY_ACK_TIMEOUTS        \
        GG82563_REG(194, 20) /* Acknowledge Timeouts */
#define GG82563_PHY_ADV_ABILITY         \
        GG82563_REG(194, 21) /* Advertised Ability */
#define GG82563_PHY_LINK_PARTNER_ADV_ABILITY \
        GG82563_REG(194, 23) /* Link Partner Advertised Ability */
#define GG82563_PHY_ADV_NEXT_PAGE       \
        GG82563_REG(194, 24) /* Advertised Next Page */
#define GG82563_PHY_LINK_PARTNER_ADV_NEXT_PAGE \
        GG82563_REG(194, 25) /* Link Partner Advertised Next page */
#define GG82563_PHY_KMRN_MISC           \
        GG82563_REG(194, 26) /* Misc. */

/* I82577 Specific Registers */
#define I82577_PHY_ADDR_REG 16
#define I82577_PHY_CFG_REG  22
#define I82577_PHY_CTRL_REG 23

/* I82577 Config Register */
#define I82577_PHY_CFG_ENABLE_CRS_ON_TX (1 << 15)
#define I82577_PHY_CFG_ENABLE_DOWNSHIFT ((1 << 10) + (1 << 11))

/* I82578 Specific Registers */
#define I82578_PHY_ADDR_REG 29

/* I82578 Downshift settings (Extended PHY Specific Control Register) */
#define I82578_EPSCR_DOWNSHIFT_ENABLE          0x0020
#define I82578_EPSCR_DOWNSHIFT_COUNTER_MASK    0x001C

/* PHY Control Register */
#define MII_CR_SPEED_SELECT_MSB 0x0040  /* bits 6,13: 10=1000, 01=100, 00=10 */
#define MII_CR_COLL_TEST_ENABLE 0x0080  /* Collision test enable */
#define MII_CR_FULL_DUPLEX      0x0100  /* FDX =1, half duplex =0 */
#define MII_CR_RESTART_AUTO_NEG 0x0200  /* Restart auto negotiation */
#define MII_CR_ISOLATE          0x0400  /* Isolate PHY from MII */
#define MII_CR_POWER_DOWN       0x0800  /* Power down */
#define MII_CR_AUTO_NEG_EN      0x1000  /* Auto Neg Enable */
#define MII_CR_SPEED_SELECT_LSB 0x2000  /* bits 6,13: 10=1000, 01=100, 00=10 */
#define MII_CR_LOOPBACK         0x4000  /* 0 = normal, 1 = loopback */
#define MII_CR_RESET            0x8000  /* 0 = normal, 1 = PHY reset */

/* PHY Status Register */
#define MII_SR_EXTENDED_CAPS     0x0001 /* Extended register capabilities */
#define MII_SR_JABBER_DETECT     0x0002 /* Jabber Detected */
#define MII_SR_LINK_STATUS       0x0004 /* Link Status 1 = link */
#define MII_SR_AUTONEG_CAPS      0x0008 /* Auto Neg Capable */
#define MII_SR_REMOTE_FAULT      0x0010 /* Remote Fault Detect */
#define MII_SR_AUTONEG_COMPLETE  0x0020 /* Auto Neg Complete */
#define MII_SR_PREAMBLE_SUPPRESS 0x0040 /* Preamble may be suppressed */
#define MII_SR_EXTENDED_STATUS   0x0100 /* Ext. status info in Reg 0x0F */
#define MII_SR_100T2_HD_CAPS     0x0200 /* 100T2 Half Duplex Capable */
#define MII_SR_100T2_FD_CAPS     0x0400 /* 100T2 Full Duplex Capable */
#define MII_SR_10T_HD_CAPS       0x0800 /* 10T   Half Duplex Capable */
#define MII_SR_10T_FD_CAPS       0x1000 /* 10T   Full Duplex Capable */
#define MII_SR_100X_HD_CAPS      0x2000 /* 100X  Half Duplex Capable */
#define MII_SR_100X_FD_CAPS      0x4000 /* 100X  Full Duplex Capable */
#define MII_SR_100T4_CAPS        0x8000 /* 100T4 Capable */

/* Autoneg Advertisement Register */
#define NWAY_AR_SELECTOR_FIELD 0x0001   /* indicates IEEE 802.3 CSMA/CD */
#define NWAY_AR_10T_HD_CAPS    0x0020   /* 10T   Half Duplex Capable */
#define NWAY_AR_10T_FD_CAPS    0x0040   /* 10T   Full Duplex Capable */
#define NWAY_AR_100TX_HD_CAPS  0x0080   /* 100TX Half Duplex Capable */
#define NWAY_AR_100TX_FD_CAPS  0x0100   /* 100TX Full Duplex Capable */
#define NWAY_AR_100T4_CAPS     0x0200   /* 100T4 Capable */
#define NWAY_AR_PAUSE          0x0400   /* Pause operation desired */
#define NWAY_AR_ASM_DIR        0x0800   /* Asymmetric Pause Direction bit */
#define NWAY_AR_REMOTE_FAULT   0x2000   /* Remote Fault detected */
#define NWAY_AR_NEXT_PAGE      0x8000   /* Next Page ability supported */

/* Link Partner Ability Register (Base Page) */
#define NWAY_LPAR_SELECTOR_FIELD 0x0000 /* LP protocol selector field */
#define NWAY_LPAR_10T_HD_CAPS    0x0020 /* LP is 10T   Half Duplex Capable */
#define NWAY_LPAR_10T_FD_CAPS    0x0040 /* LP is 10T   Full Duplex Capable */
#define NWAY_LPAR_100TX_HD_CAPS  0x0080 /* LP is 100TX Half Duplex Capable */
#define NWAY_LPAR_100TX_FD_CAPS  0x0100 /* LP is 100TX Full Duplex Capable */
#define NWAY_LPAR_100T4_CAPS     0x0200 /* LP is 100T4 Capable */
#define NWAY_LPAR_PAUSE          0x0400 /* LP Pause operation desired */
#define NWAY_LPAR_ASM_DIR        0x0800 /* LP Asymmetric Pause Direction bit */
#define NWAY_LPAR_REMOTE_FAULT   0x2000 /* LP has detected Remote Fault */
#define NWAY_LPAR_ACKNOWLEDGE    0x4000 /* LP has rx'd link code word */
#define NWAY_LPAR_NEXT_PAGE      0x8000 /* Next Page ability supported */

/* Autoneg Expansion Register */
#define NWAY_ER_LP_NWAY_CAPS      0x0001 /* LP has Auto Neg Capability */
#define NWAY_ER_PAGE_RXD          0x0002 /* LP is 10T   Half Duplex Capable */
#define NWAY_ER_NEXT_PAGE_CAPS    0x0004 /* LP is 10T   Full Duplex Capable */
#define NWAY_ER_LP_NEXT_PAGE_CAPS 0x0008 /* LP is 100TX Half Duplex Capable */
#define NWAY_ER_PAR_DETECT_FAULT  0x0010 /* LP is 100TX Full Duplex Capable */

/* Next Page TX Register */
#define NPTX_MSG_CODE_FIELD 0x0001 /* NP msg code or unformatted data */
#define NPTX_TOGGLE         0x0800 /* Toggles between exchanges
                                    * of different NP
                                    */
#define NPTX_ACKNOWLDGE2    0x1000 /* 1 = will comply with msg
                                    * 0 = cannot comply with msg
                                    */
#define NPTX_MSG_PAGE       0x2000 /* formatted(1)/unformatted(0) pg */
#define NPTX_NEXT_PAGE      0x8000 /* 1 = addition NP will follow
                                    * 0 = sending last NP
                                    */

/* Link Partner Next Page Register */
#define LP_RNPR_MSG_CODE_FIELD 0x0001 /* NP msg code or unformatted data */
#define LP_RNPR_TOGGLE         0x0800 /* Toggles between exchanges
                                       * of different NP
                                       */
#define LP_RNPR_ACKNOWLDGE2    0x1000 /* 1 = will comply with msg
                                       * 0 = cannot comply with msg
                                       */
#define LP_RNPR_MSG_PAGE       0x2000  /* formatted(1)/unformatted(0) pg */
#define LP_RNPR_ACKNOWLDGE     0x4000  /* 1 = ACK / 0 = NO ACK */
#define LP_RNPR_NEXT_PAGE      0x8000  /* 1 = addition NP will follow
                                        * 0 = sending last NP
                                        */

/* 1000BASE-T Control Register */
#define CR_1000T_ASYM_PAUSE      0x0080 /* Advertise asymmetric pause bit */
#define CR_1000T_HD_CAPS         0x0100 /* Advertise 1000T HD capability */
#define CR_1000T_FD_CAPS         0x0200 /* Advertise 1000T FD capability  */
#define CR_1000T_REPEATER_DTE    0x0400 /* 1=Repeater/switch device port */
                                        /* 0=DTE device */
#define CR_1000T_MS_VALUE        0x0800 /* 1=Configure PHY as Master */
                                        /* 0=Configure PHY as Slave */
#define CR_1000T_MS_ENABLE       0x1000 /* 1=Master/Slave manual config value */
                                        /* 0=Automatic Master/Slave config */
#define CR_1000T_TEST_MODE_NORMAL 0x0000 /* Normal Operation */
#define CR_1000T_TEST_MODE_1     0x2000 /* Transmit Waveform test */
#define CR_1000T_TEST_MODE_2     0x4000 /* Master Transmit Jitter test */
#define CR_1000T_TEST_MODE_3     0x6000 /* Slave Transmit Jitter test */
#define CR_1000T_TEST_MODE_4     0x8000 /* Transmitter Distortion test */

/* 1000BASE-T Status Register */
#define SR_1000T_IDLE_ERROR_CNT   0x00FF /* Num idle errors since last read */
#define SR_1000T_ASYM_PAUSE_DIR   0x0100 /* LP asymmetric pause direction bit */
#define SR_1000T_LP_HD_CAPS       0x0400 /* LP is 1000T HD capable */
#define SR_1000T_LP_FD_CAPS       0x0800 /* LP is 1000T FD capable */
#define SR_1000T_REMOTE_RX_STATUS 0x1000 /* Remote receiver OK */
#define SR_1000T_LOCAL_RX_STATUS  0x2000 /* Local receiver OK */
#define SR_1000T_MS_CONFIG_RES    0x4000 /* 1=Local TX is Master, 0=Slave */
#define SR_1000T_MS_CONFIG_FAULT  0x8000 /* Master/Slave config fault */
#define SR_1000T_REMOTE_RX_STATUS_SHIFT          12
#define SR_1000T_LOCAL_RX_STATUS_SHIFT           13
#define SR_1000T_PHY_EXCESSIVE_IDLE_ERR_COUNT    5
#define FFE_IDLE_ERR_COUNT_TIMEOUT_20            20
#define FFE_IDLE_ERR_COUNT_TIMEOUT_100           100

/* Extended Status Register */
#define IEEE_ESR_1000T_HD_CAPS 0x1000 /* 1000T HD capable */
#define IEEE_ESR_1000T_FD_CAPS 0x2000 /* 1000T FD capable */
#define IEEE_ESR_1000X_HD_CAPS 0x4000 /* 1000X HD capable */
#define IEEE_ESR_1000X_FD_CAPS 0x8000 /* 1000X FD capable */

#define PHY_TX_POLARITY_MASK   0x0100 /* register 10h bit 8 (polarity bit) */
#define PHY_TX_NORMAL_POLARITY 0      /* register 10h bit 8 (normal polarity) */

#define AUTO_POLARITY_DISABLE  0x0010 /* register 11h bit 4 */
                                      /* (0=enable, 1=disable) */

/* M88E1000 PHY Specific Control Register */
#define M88E1000_PSCR_JABBER_DISABLE    0x0001 /* 1=Jabber Function disabled */
#define M88E1000_PSCR_POLARITY_REVERSAL 0x0002 /* 1=Polarity Reversal enabled */
#define M88E1000_PSCR_SQE_TEST          0x0004 /* 1=SQE Test enabled */
#define M88E1000_PSCR_CLK125_DISABLE    0x0010 /* 1=CLK125 low,
                                                * 0=CLK125 toggling
                                                */
#define M88E1000_PSCR_MDI_MANUAL_MODE  0x0000  /* MDI Crossover Mode bits 6:5 */
                                               /* Manual MDI configuration */
#define M88E1000_PSCR_MDIX_MANUAL_MODE 0x0020  /* Manual MDIX configuration */
#define M88E1000_PSCR_AUTO_X_1000T     0x0040  /* 1000BASE-T: Auto crossover,
                                                *  100BASE-TX/10BASE-T:
                                                *  MDI Mode
                                                */
#define M88E1000_PSCR_AUTO_X_MODE      0x0060  /* Auto crossover enabled
                                                * all speeds.
                                                */
#define M88E1000_PSCR_10BT_EXT_DIST_ENABLE 0x0080
                                        /* 1=Enable Extended 10BASE-T distance
                                         * (Lower 10BASE-T RX Threshold)
                                         * 0=Normal 10BASE-T RX Threshold */
#define M88E1000_PSCR_MII_5BIT_ENABLE      0x0100
                                        /* 1=5-Bit interface in 100BASE-TX
                                         * 0=MII interface in 100BASE-TX */
#define M88E1000_PSCR_SCRAMBLER_DISABLE    0x0200 /* 1=Scrambler disable */
#define M88E1000_PSCR_FORCE_LINK_GOOD      0x0400 /* 1=Force link good */
#define M88E1000_PSCR_ASSERT_CRS_ON_TX     0x0800 /* 1=Assert CRS on Transmit */

#define M88E1000_PSCR_POLARITY_REVERSAL_SHIFT    1
#define M88E1000_PSCR_AUTO_X_MODE_SHIFT          5
#define M88E1000_PSCR_10BT_EXT_DIST_ENABLE_SHIFT 7

/* M88E1000 PHY Specific Status Register */
#define M88E1000_PSSR_JABBER             0x0001 /* 1=Jabber */
#define M88E1000_PSSR_REV_POLARITY       0x0002 /* 1=Polarity reversed */
#define M88E1000_PSSR_DOWNSHIFT          0x0020 /* 1=Downshifted */
#define M88E1000_PSSR_MDIX               0x0040 /* 1=MDIX; 0=MDI */
#define M88E1000_PSSR_CABLE_LENGTH       0x0380 /* 0=<50M;1=50-80M;2=80-110M;
                                            * 3=110-140M;4=>140M */
#define M88E1000_PSSR_LINK               0x0400 /* 1=Link up, 0=Link down */
#define M88E1000_PSSR_SPD_DPLX_RESOLVED  0x0800 /* 1=Speed & Duplex resolved */
#define M88E1000_PSSR_PAGE_RCVD          0x1000 /* 1=Page received */
#define M88E1000_PSSR_DPLX               0x2000 /* 1=Duplex 0=Half Duplex */
#define M88E1000_PSSR_SPEED              0xC000 /* Speed, bits 14:15 */
#define M88E1000_PSSR_10MBS              0x0000 /* 00=10Mbs */
#define M88E1000_PSSR_100MBS             0x4000 /* 01=100Mbs */
#define M88E1000_PSSR_1000MBS            0x8000 /* 10=1000Mbs */

#define M88E1000_PSSR_REV_POLARITY_SHIFT 1
#define M88E1000_PSSR_DOWNSHIFT_SHIFT    5
#define M88E1000_PSSR_MDIX_SHIFT         6
#define M88E1000_PSSR_CABLE_LENGTH_SHIFT 7

/* M88E1000 Extended PHY Specific Control Register */
#define M88E1000_EPSCR_FIBER_LOOPBACK 0x4000 /* 1=Fiber loopback */
#define M88E1000_EPSCR_DOWN_NO_IDLE   0x8000 /* 1=Lost lock detect enabled.
                                              * Will assert lost lock and bring
                                              * link down if idle not seen
                                              * within 1ms in 1000BASE-T
                                              */
/* Number of times we will attempt to autonegotiate before downshifting if we
 * are the master */
#define M88E1000_EPSCR_MASTER_DOWNSHIFT_MASK 0x0C00
#define M88E1000_EPSCR_MASTER_DOWNSHIFT_1X   0x0000
#define M88E1000_EPSCR_MASTER_DOWNSHIFT_2X   0x0400
#define M88E1000_EPSCR_MASTER_DOWNSHIFT_3X   0x0800
#define M88E1000_EPSCR_MASTER_DOWNSHIFT_4X   0x0C00
/* Number of times we will attempt to autonegotiate before downshifting if we
 * are the slave */
#define M88E1000_EPSCR_SLAVE_DOWNSHIFT_MASK  0x0300
#define M88E1000_EPSCR_SLAVE_DOWNSHIFT_DIS   0x0000
#define M88E1000_EPSCR_SLAVE_DOWNSHIFT_1X    0x0100
#define M88E1000_EPSCR_SLAVE_DOWNSHIFT_2X    0x0200
#define M88E1000_EPSCR_SLAVE_DOWNSHIFT_3X    0x0300
#define M88E1000_EPSCR_TX_CLK_2_5     0x0060 /* 2.5 MHz TX_CLK */
#define M88E1000_EPSCR_TX_CLK_25      0x0070 /* 25  MHz TX_CLK */
#define M88E1000_EPSCR_TX_CLK_0       0x0000 /* NO  TX_CLK */

/* M88EC018 Rev 2 specific DownShift settings */
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_MASK  0x0E00
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_1X    0x0000
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_2X    0x0200
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_3X    0x0400
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_4X    0x0600
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_5X    0x0800
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_6X    0x0A00
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_7X    0x0C00
#define M88EC018_EPSCR_DOWNSHIFT_COUNTER_8X    0x0E00

/* M88E1141 specific */
#define M88E1000_EPSCR_TX_TIME_CTRL       0x0002 /* Add Delay */
#define M88E1000_EPSCR_RX_TIME_CTRL       0x0080 /* Add Delay */

/* IGP01E1000 Specific Port Config Register - R/W */
#define IGP01E1000_PSCFR_AUTO_MDIX_PAR_DETECT  0x0010
#define IGP01E1000_PSCFR_PRE_EN                0x0020
#define IGP01E1000_PSCFR_SMART_SPEED           0x0080
#define IGP01E1000_PSCFR_DISABLE_TPLOOPBACK    0x0100
#define IGP01E1000_PSCFR_DISABLE_JABBER        0x0400
#define IGP01E1000_PSCFR_DISABLE_TRANSMIT      0x2000

/* IGP01E1000 Specific Port Status Register - R/O */
#define IGP01E1000_PSSR_AUTONEG_FAILED         0x0001 /* RO LH SC */
#define IGP01E1000_PSSR_POLARITY_REVERSED      0x0002
#define IGP01E1000_PSSR_CABLE_LENGTH           0x007C
#define IGP01E1000_PSSR_FULL_DUPLEX            0x0200
#define IGP01E1000_PSSR_LINK_UP                0x0400
#define IGP01E1000_PSSR_MDIX                   0x0800
#define IGP01E1000_PSSR_SPEED_MASK             0xC000 /* speed bits mask */
#define IGP01E1000_PSSR_SPEED_10MBPS           0x4000
#define IGP01E1000_PSSR_SPEED_100MBPS          0x8000
#define IGP01E1000_PSSR_SPEED_1000MBPS         0xC000
#define IGP01E1000_PSSR_CABLE_LENGTH_SHIFT     0x0002 /* shift right 2 */
#define IGP01E1000_PSSR_MDIX_SHIFT             0x000B /* shift right 11 */

/* IGP01E1000 Specific Port Control Register - R/W */
#define IGP01E1000_PSCR_TP_LOOPBACK            0x0010
#define IGP01E1000_PSCR_CORRECT_NC_SCMBLR      0x0200
#define IGP01E1000_PSCR_TEN_CRS_SELECT         0x0400
#define IGP01E1000_PSCR_FLIP_CHIP              0x0800
#define IGP01E1000_PSCR_AUTO_MDIX              0x1000
#define IGP01E1000_PSCR_FORCE_MDI_MDIX         0x2000 /* 0-MDI, 1-MDIX */

/* IGP01E1000 Specific Port Link Health Register */
#define IGP01E1000_PLHR_SS_DOWNGRADE           0x8000
#define IGP01E1000_PLHR_GIG_SCRAMBLER_ERROR    0x4000
#define IGP01E1000_PLHR_MASTER_FAULT           0x2000
#define IGP01E1000_PLHR_MASTER_RESOLUTION      0x1000
#define IGP01E1000_PLHR_GIG_REM_RCVR_NOK       0x0800 /* LH */
#define IGP01E1000_PLHR_IDLE_ERROR_CNT_OFLOW   0x0400 /* LH */
#define IGP01E1000_PLHR_DATA_ERR_1             0x0200 /* LH */
#define IGP01E1000_PLHR_DATA_ERR_0             0x0100
#define IGP01E1000_PLHR_AUTONEG_FAULT          0x0040
#define IGP01E1000_PLHR_AUTONEG_ACTIVE         0x0010
#define IGP01E1000_PLHR_VALID_CHANNEL_D        0x0008
#define IGP01E1000_PLHR_VALID_CHANNEL_C        0x0004
#define IGP01E1000_PLHR_VALID_CHANNEL_B        0x0002
#define IGP01E1000_PLHR_VALID_CHANNEL_A        0x0001

/* IGP01E1000 Channel Quality Register */
#define IGP01E1000_MSE_CHANNEL_D        0x000F
#define IGP01E1000_MSE_CHANNEL_C        0x00F0
#define IGP01E1000_MSE_CHANNEL_B        0x0F00
#define IGP01E1000_MSE_CHANNEL_A        0xF000

#define IGP02E1000_PM_SPD                         0x0001  /* Smart Power Down */
#define IGP02E1000_PM_D3_LPLU                     0x0004  /* Enable LPLU in non-D0a modes */
#define IGP02E1000_PM_D0_LPLU                     0x0002  /* Enable LPLU in D0a mode */

/* IGP01E1000 DSP reset macros */
#define DSP_RESET_ENABLE     0x0
#define DSP_RESET_DISABLE    0x2
#define E1000_MAX_DSP_RESETS 10

/* IGP01E1000 & IGP02E1000 AGC Registers */

#define IGP01E1000_AGC_LENGTH_SHIFT 7         /* Coarse - 13:11, Fine - 10:7 */
#define IGP02E1000_AGC_LENGTH_SHIFT 9         /* Coarse - 15:13, Fine - 12:9 */

/* IGP02E1000 AGC Register Length 9-bit mask */
#define IGP02E1000_AGC_LENGTH_MASK  0x7F

/* 7 bits (3 Coarse + 4 Fine) --> 128 optional values */
#define IGP01E1000_AGC_LENGTH_TABLE_SIZE 128
#define IGP02E1000_AGC_LENGTH_TABLE_SIZE 113

/* The precision error of the cable length is +/- 10 meters */
#define IGP01E1000_AGC_RANGE    10
#define IGP02E1000_AGC_RANGE    15

/* IGP01E1000 PCS Initialization register */
/* bits 3:6 in the PCS registers stores the channels polarity */
#define IGP01E1000_PHY_POLARITY_MASK    0x0078

/* IGP01E1000 GMII FIFO Register */
#define IGP01E1000_GMII_FLEX_SPD               0x10 /* Enable flexible speed
                                                     * on Link-Up */
#define IGP01E1000_GMII_SPD                    0x20 /* Enable SPD */

/* IGP01E1000 Analog Register */
#define IGP01E1000_ANALOG_SPARE_FUSE_STATUS       0x20D1
#define IGP01E1000_ANALOG_FUSE_STATUS             0x20D0
#define IGP01E1000_ANALOG_FUSE_CONTROL            0x20DC
#define IGP01E1000_ANALOG_FUSE_BYPASS             0x20DE

#define IGP01E1000_ANALOG_FUSE_POLY_MASK            0xF000
#define IGP01E1000_ANALOG_FUSE_FINE_MASK            0x0F80
#define IGP01E1000_ANALOG_FUSE_COARSE_MASK          0x0070
#define IGP01E1000_ANALOG_SPARE_FUSE_ENABLED        0x0100
#define IGP01E1000_ANALOG_FUSE_ENABLE_SW_CONTROL    0x0002

#define IGP01E1000_ANALOG_FUSE_COARSE_THRESH        0x0040
#define IGP01E1000_ANALOG_FUSE_COARSE_10            0x0010
#define IGP01E1000_ANALOG_FUSE_FINE_1               0x0080
#define IGP01E1000_ANALOG_FUSE_FINE_10              0x0500

/* GG82563 PHY Specific Status Register (Page 0, Register 16 */
#define GG82563_PSCR_DISABLE_JABBER             0x0001 /* 1=Disable Jabber */
#define GG82563_PSCR_POLARITY_REVERSAL_DISABLE  0x0002 /* 1=Polarity Reversal Disabled */
#define GG82563_PSCR_POWER_DOWN                 0x0004 /* 1=Power Down */
#define GG82563_PSCR_COPPER_TRANSMITER_DISABLE  0x0008 /* 1=Transmitter Disabled */
#define GG82563_PSCR_CROSSOVER_MODE_MASK        0x0060
#define GG82563_PSCR_CROSSOVER_MODE_MDI         0x0000 /* 00=Manual MDI configuration */
#define GG82563_PSCR_CROSSOVER_MODE_MDIX        0x0020 /* 01=Manual MDIX configuration */
#define GG82563_PSCR_CROSSOVER_MODE_AUTO        0x0060 /* 11=Automatic crossover */
#define GG82563_PSCR_ENALBE_EXTENDED_DISTANCE   0x0080 /* 1=Enable Extended Distance */
#define GG82563_PSCR_ENERGY_DETECT_MASK         0x0300
#define GG82563_PSCR_ENERGY_DETECT_OFF          0x0000 /* 00,01=Off */
#define GG82563_PSCR_ENERGY_DETECT_RX           0x0200 /* 10=Sense on Rx only (Energy Detect) */
#define GG82563_PSCR_ENERGY_DETECT_RX_TM        0x0300 /* 11=Sense and Tx NLP */
#define GG82563_PSCR_FORCE_LINK_GOOD            0x0400 /* 1=Force Link Good */
#define GG82563_PSCR_DOWNSHIFT_ENABLE           0x0800 /* 1=Enable Downshift */
#define GG82563_PSCR_DOWNSHIFT_COUNTER_MASK     0x7000
#define GG82563_PSCR_DOWNSHIFT_COUNTER_SHIFT    12

/* PHY Specific Status Register (Page 0, Register 17) */
#define GG82563_PSSR_JABBER                0x0001 /* 1=Jabber */
#define GG82563_PSSR_POLARITY              0x0002 /* 1=Polarity Reversed */
#define GG82563_PSSR_LINK                  0x0008 /* 1=Link is Up */
#define GG82563_PSSR_ENERGY_DETECT         0x0010 /* 1=Sleep, 0=Active */
#define GG82563_PSSR_DOWNSHIFT             0x0020 /* 1=Downshift */
#define GG82563_PSSR_CROSSOVER_STATUS      0x0040 /* 1=MDIX, 0=MDI */
#define GG82563_PSSR_RX_PAUSE_ENABLED      0x0100 /* 1=Receive Pause Enabled */
#define GG82563_PSSR_TX_PAUSE_ENABLED      0x0200 /* 1=Transmit Pause Enabled */
#define GG82563_PSSR_LINK_UP               0x0400 /* 1=Link Up */
#define GG82563_PSSR_SPEED_DUPLEX_RESOLVED 0x0800 /* 1=Resolved */
#define GG82563_PSSR_PAGE_RECEIVED         0x1000 /* 1=Page Received */
#define GG82563_PSSR_DUPLEX                0x2000 /* 1-Full-Duplex */
#define GG82563_PSSR_SPEED_MASK            0xC000
#define GG82563_PSSR_SPEED_10MBPS          0x0000 /* 00=10Mbps */
#define GG82563_PSSR_SPEED_100MBPS         0x4000 /* 01=100Mbps */
#define GG82563_PSSR_SPEED_1000MBPS        0x8000 /* 10=1000Mbps */

/* PHY Specific Status Register 2 (Page 0, Register 19) */
#define GG82563_PSSR2_JABBER                0x0001 /* 1=Jabber */
#define GG82563_PSSR2_POLARITY_CHANGED      0x0002 /* 1=Polarity Changed */
#define GG82563_PSSR2_ENERGY_DETECT_CHANGED 0x0010 /* 1=Energy Detect Changed */
#define GG82563_PSSR2_DOWNSHIFT_INTERRUPT   0x0020 /* 1=Downshift Detected */
#define GG82563_PSSR2_MDI_CROSSOVER_CHANGE  0x0040 /* 1=Crossover Changed */
#define GG82563_PSSR2_FALSE_CARRIER         0x0100 /* 1=False Carrier */
#define GG82563_PSSR2_SYMBOL_ERROR          0x0200 /* 1=Symbol Error */
#define GG82563_PSSR2_LINK_STATUS_CHANGED   0x0400 /* 1=Link Status Changed */
#define GG82563_PSSR2_AUTO_NEG_COMPLETED    0x0800 /* 1=Auto-Neg Completed */
#define GG82563_PSSR2_PAGE_RECEIVED         0x1000 /* 1=Page Received */
#define GG82563_PSSR2_DUPLEX_CHANGED        0x2000 /* 1=Duplex Changed */
#define GG82563_PSSR2_SPEED_CHANGED         0x4000 /* 1=Speed Changed */
#define GG82563_PSSR2_AUTO_NEG_ERROR        0x8000 /* 1=Auto-Neg Error */

/* PHY Specific Control Register 2 (Page 0, Register 26) */
#define GG82563_PSCR2_10BT_POLARITY_FORCE           0x0002 /* 1=Force Negative Polarity */
#define GG82563_PSCR2_1000MB_TEST_SELECT_MASK       0x000C
#define GG82563_PSCR2_1000MB_TEST_SELECT_NORMAL     0x0000 /* 00,01=Normal Operation */
#define GG82563_PSCR2_1000MB_TEST_SELECT_112NS      0x0008 /* 10=Select 112ns Sequence */
#define GG82563_PSCR2_1000MB_TEST_SELECT_16NS       0x000C /* 11=Select 16ns Sequence */
#define GG82563_PSCR2_REVERSE_AUTO_NEG              0x2000 /* 1=Reverse Auto-Negotiation */
#define GG82563_PSCR2_1000BT_DISABLE                0x4000 /* 1=Disable 1000BASE-T */
#define GG82563_PSCR2_TRANSMITER_TYPE_MASK          0x8000
#define GG82563_PSCR2_TRANSMITTER_TYPE_CLASS_B      0x0000 /* 0=Class B */
#define GG82563_PSCR2_TRANSMITTER_TYPE_CLASS_A      0x8000 /* 1=Class A */

/* MAC Specific Control Register (Page 2, Register 21) */
/* Tx clock speed for Link Down and 1000BASE-T for the following speeds */
#define GG82563_MSCR_TX_CLK_MASK                    0x0007
#define GG82563_MSCR_TX_CLK_10MBPS_2_5MHZ           0x0004
#define GG82563_MSCR_TX_CLK_100MBPS_25MHZ           0x0005
#define GG82563_MSCR_TX_CLK_1000MBPS_2_5MHZ         0x0006
#define GG82563_MSCR_TX_CLK_1000MBPS_25MHZ          0x0007

#define GG82563_MSCR_ASSERT_CRS_ON_TX               0x0010 /* 1=Assert */

/* DSP Distance Register (Page 5, Register 26) */
#define GG82563_DSPD_CABLE_LENGTH               0x0007 /* 0 = <50M;
                                                          1 = 50-80M;
                                                          2 = 80-110M;
                                                          3 = 110-140M;
                                                          4 = >140M */

/* Kumeran Mode Control Register (Page 193, Register 16) */
#define GG82563_KMCR_PHY_LEDS_EN                    0x0020 /* 1=PHY LEDs, 0=Kumeran Inband LEDs */
#define GG82563_KMCR_FORCE_LINK_UP                  0x0040 /* 1=Force Link Up */
#define GG82563_KMCR_SUPPRESS_SGMII_EPD_EXT         0x0080
#define GG82563_KMCR_MDIO_BUS_SPEED_SELECT_MASK     0x0400
#define GG82563_KMCR_MDIO_BUS_SPEED_SELECT          0x0400 /* 1=6.25MHz, 0=0.8MHz */
#define GG82563_KMCR_PASS_FALSE_CARRIER             0x0800

/* Power Management Control Register (Page 193, Register 20) */
#define GG82563_PMCR_ENABLE_ELECTRICAL_IDLE         0x0001 /* 1=Enable SERDES Electrical Idle */
#define GG82563_PMCR_DISABLE_PORT                   0x0002 /* 1=Disable Port */
#define GG82563_PMCR_DISABLE_SERDES                 0x0004 /* 1=Disable SERDES */
#define GG82563_PMCR_REVERSE_AUTO_NEG               0x0008 /* 1=Enable Reverse Auto-Negotiation */
#define GG82563_PMCR_DISABLE_1000_NON_D0            0x0010 /* 1=Disable 1000Mbps Auto-Neg in non D0 */
#define GG82563_PMCR_DISABLE_1000                   0x0020 /* 1=Disable 1000Mbps Auto-Neg Always */
#define GG82563_PMCR_REVERSE_AUTO_NEG_D0A           0x0040 /* 1=Enable D0a Reverse Auto-Negotiation */
#define GG82563_PMCR_FORCE_POWER_STATE              0x0080 /* 1=Force Power State */
#define GG82563_PMCR_PROGRAMMED_POWER_STATE_MASK    0x0300
#define GG82563_PMCR_PROGRAMMED_POWER_STATE_DR      0x0000 /* 00=Dr */
#define GG82563_PMCR_PROGRAMMED_POWER_STATE_D0U     0x0100 /* 01=D0u */
#define GG82563_PMCR_PROGRAMMED_POWER_STATE_D0A     0x0200 /* 10=D0a */
#define GG82563_PMCR_PROGRAMMED_POWER_STATE_D3      0x0300 /* 11=D3 */

/* In-Band Control Register (Page 194, Register 18) */
#define GG82563_ICR_DIS_PADDING                     0x0010 /* Disable Padding Use */

/* Bit definitions for valid PHY IDs. */
/* I = Integrated
 * E = External
 */
#define M88_VENDOR           0x0141
#define M88E1000_E_PHY_ID    0x01410C50
#define M88E1000_I_PHY_ID    0x01410C30
#define M88E1011_I_PHY_ID    0x01410C20
#define IGP01E1000_I_PHY_ID  0x02A80380
#define M88E1000_12_PHY_ID   M88E1000_E_PHY_ID
#define M88E1000_14_PHY_ID   M88E1000_E_PHY_ID
#define M88E1011_I_REV_4     0x04
#define M88E1111_I_PHY_ID    0x01410CC0
#define M88E1112_E_PHY_ID    0x01410C90
#define I347AT4_E_PHY_ID     0x01410DC0
#define L1LXT971A_PHY_ID     0x001378E0
#define GG82563_E_PHY_ID     0x01410CA0
#define BME1000_E_PHY_ID     0x01410CB0
#define BME1000_E_PHY_ID_R2  0x01410CB1
#define M88E1543_E_PHY_ID    0x01410EA0
#define I82577_E_PHY_ID      0x01540050
#define I82578_E_PHY_ID      0x004DD040
#define I82579_E_PHY_ID      0x01540090
#define I217_E_PHY_ID        0x015400A0
#define I82580_I_PHY_ID      0x015403A0
#define I350_I_PHY_ID        0x015403B0
#define I210_I_PHY_ID        0x01410C00
#define IGP04E1000_E_PHY_ID  0x02A80391
#define M88E1141_E_PHY_ID    0x01410CD0
#define M88E1512_E_PHY_ID    0x01410DD0

/* Bits...
 * 15-5: page
 * 4-0: register offset
 */
#define PHY_PAGE_SHIFT        5
#define PHY_REG(page, reg)    \
        (((page) << PHY_PAGE_SHIFT) | ((reg) & MAX_PHY_REG_ADDRESS))

#define IGP3_PHY_PORT_CTRL           \
        PHY_REG(769, 17) /* Port General Configuration */
#define IGP3_PHY_RATE_ADAPT_CTRL \
        PHY_REG(769, 25) /* Rate Adapter Control Register */

#define IGP3_KMRN_FIFO_CTRL_STATS \
        PHY_REG(770, 16) /* KMRN FIFO's control/status register */
#define IGP3_KMRN_POWER_MNG_CTRL \
        PHY_REG(770, 17) /* KMRN Power Management Control Register */
#define IGP3_KMRN_INBAND_CTRL \
        PHY_REG(770, 18) /* KMRN Inband Control Register */
#define IGP3_KMRN_DIAG \
        PHY_REG(770, 19) /* KMRN Diagnostic register */
#define IGP3_KMRN_DIAG_PCS_LOCK_LOSS 0x0002 /* RX PCS is not synced */
#define IGP3_KMRN_ACK_TIMEOUT \
        PHY_REG(770, 20) /* KMRN Acknowledge Timeouts register */

#define IGP3_VR_CTRL \
        PHY_REG(776, 18) /* Voltage regulator control register */
#define IGP3_VR_CTRL_MODE_SHUT       0x0200 /* Enter powerdown, shutdown VRs */
#define IGP3_VR_CTRL_MODE_MASK       0x0300 /* Shutdown VR Mask */

#define IGP3_CAPABILITY \
        PHY_REG(776, 19) /* IGP3 Capability Register */

/* Capabilities for SKU Control  */
#define IGP3_CAP_INITIATE_TEAM       0x0001 /* Able to initiate a team */
#define IGP3_CAP_WFM                 0x0002 /* Support WoL and PXE */
#define IGP3_CAP_ASF                 0x0004 /* Support ASF */
#define IGP3_CAP_LPLU                0x0008 /* Support Low Power Link Up */
#define IGP3_CAP_DC_AUTO_SPEED       0x0010 /* Support AC/DC Auto Link Speed */
#define IGP3_CAP_SPD                 0x0020 /* Support Smart Power Down */
#define IGP3_CAP_MULT_QUEUE          0x0040 /* Support 2 tx & 2 rx queues */
#define IGP3_CAP_RSS                 0x0080 /* Support RSS */
#define IGP3_CAP_8021PQ              0x0100 /* Support 802.1Q & 802.1p */
#define IGP3_CAP_AMT_CB              0x0200 /* Support active manageability and circuit breaker */

#define IGP3_PPC_JORDAN_EN           0x0001
#define IGP3_PPC_JORDAN_GIGA_SPEED   0x0002

#define IGP3_KMRN_PMC_EE_IDLE_LINK_DIS         0x0001
#define IGP3_KMRN_PMC_K0S_ENTRY_LATENCY_MASK   0x001E
#define IGP3_KMRN_PMC_K0S_MODE1_EN_GIGA        0x0020
#define IGP3_KMRN_PMC_K0S_MODE1_EN_100         0x0040

#define IGP3E1000_PHY_MISC_CTRL                0x1B   /* Misc. Ctrl register */
#define IGP3_PHY_MISC_DUPLEX_MANUAL_SET        0x1000 /* Duplex Manual Set */

#define IGP3_KMRN_EXT_CTRL  PHY_REG(770, 18)
#define IGP3_KMRN_EC_DIS_INBAND    0x0080

#define IGP03E1000_E_PHY_ID  0x02A80390
#define IFE_E_PHY_ID         0x02A80330 /* 10/100 PHY */
#define IFE_PLUS_E_PHY_ID    0x02A80320
#define IFE_C_E_PHY_ID       0x02A80310

#define IFE_PHY_EXTENDED_STATUS_CONTROL   0x10  /* 100BaseTx Extended Status, Control and Address */
#define IFE_PHY_SPECIAL_CONTROL           0x11  /* 100BaseTx PHY special control register */
#define IFE_PHY_RCV_FALSE_CARRIER         0x13  /* 100BaseTx Receive False Carrier Counter */
#define IFE_PHY_RCV_DISCONNECT            0x14  /* 100BaseTx Receive Disconnect Counter */
#define IFE_PHY_RCV_ERROT_FRAME           0x15  /* 100BaseTx Receive Error Frame Counter */
#define IFE_PHY_RCV_SYMBOL_ERR            0x16  /* Receive Symbol Error Counter */
#define IFE_PHY_PREM_EOF_ERR              0x17  /* 100BaseTx Receive Premature End Of Frame Error Counter */
#define IFE_PHY_RCV_EOF_ERR               0x18  /* 10BaseT Receive End Of Frame Error Counter */
#define IFE_PHY_TX_JABBER_DETECT          0x19  /* 10BaseT Transmit Jabber Detect Counter */
#define IFE_PHY_EQUALIZER                 0x1A  /* PHY Equalizer Control and Status */
#define IFE_PHY_SPECIAL_CONTROL_LED       0x1B  /* PHY special control and LED configuration */
#define IFE_PHY_MDIX_CONTROL              0x1C  /* MDI/MDI-X Control register */
#define IFE_PHY_HWI_CONTROL               0x1D  /* Hardware Integrity Control (HWI) */

#define IFE_PESC_REDUCED_POWER_DOWN_DISABLE  0x2000  /* Default 1 = Disable auto reduced power down */
#define IFE_PESC_100BTX_POWER_DOWN           0x0400  /* Indicates the power state of 100BASE-TX */
#define IFE_PESC_10BTX_POWER_DOWN            0x0200  /* Indicates the power state of 10BASE-T */
#define IFE_PESC_POLARITY_REVERSED           0x0100  /* Indicates 10BASE-T polarity */
#define IFE_PESC_PHY_ADDR_MASK               0x007C  /* Bit 6:2 for sampled PHY address */
#define IFE_PESC_SPEED                       0x0002  /* Auto-negotiation speed result 1=100Mbs, 0=10Mbs */
#define IFE_PESC_DUPLEX                      0x0001  /* Auto-negotiation duplex result 1=Full, 0=Half */
#define IFE_PESC_POLARITY_REVERSED_SHIFT     8

#define IFE_PSC_DISABLE_DYNAMIC_POWER_DOWN   0x0100  /* 1 = Dynamic Power Down disabled */
#define IFE_PSC_FORCE_POLARITY               0x0020  /* 1=Reversed Polarity, 0=Normal */
#define IFE_PSC_AUTO_POLARITY_DISABLE        0x0010  /* 1=Auto Polarity Disabled, 0=Enabled */
#define IFE_PSC_JABBER_FUNC_DISABLE          0x0001  /* 1=Jabber Disabled, 0=Normal Jabber Operation */
#define IFE_PSC_FORCE_POLARITY_SHIFT         5
#define IFE_PSC_AUTO_POLARITY_DISABLE_SHIFT  4

#define IFE_PMC_AUTO_MDIX                    0x0080  /* 1=enable MDI/MDI-X feature, default 0=disabled */
#define IFE_PMC_FORCE_MDIX                   0x0040  /* 1=force MDIX-X, 0=force MDI */
#define IFE_PMC_MDIX_STATUS                  0x0020  /* 1=MDI-X, 0=MDI */
#define IFE_PMC_AUTO_MDIX_COMPLETE           0x0010  /* Resolution algorithm is completed */
#define IFE_PMC_MDIX_MODE_SHIFT              6
#define IFE_PHC_MDIX_RESET_ALL_MASK          0x0000  /* Disable auto MDI-X */

#define IFE_PHC_HWI_ENABLE                   0x8000  /* Enable the HWI feature */
#define IFE_PHC_ABILITY_CHECK                0x4000  /* 1= Test Passed, 0=failed */
#define IFE_PHC_TEST_EXEC                    0x2000  /* PHY launch test pulses on the wire */
#define IFE_PHC_HIGHZ                        0x0200  /* 1 = Open Circuit */
#define IFE_PHC_LOWZ                         0x0400  /* 1 = Short Circuit */
#define IFE_PHC_LOW_HIGH_Z_MASK              0x0600  /* Mask for indication type of problem on the line */
#define IFE_PHC_DISTANCE_MASK                0x01FF  /* Mask for distance to the cable problem, in 80cm granularity */
#define IFE_PHC_RESET_ALL_MASK               0x0000  /* Disable HWI */
#define IFE_PSCL_PROBE_MODE                  0x0020  /* LED Probe mode */
#define IFE_PSCL_PROBE_LEDS_OFF              0x0006  /* Force LEDs 0 and 2 off */
#define IFE_PSCL_PROBE_LEDS_ON               0x0007  /* Force LEDs 0 and 2 on */

#define ICH_FLASH_COMMAND_TIMEOUT            5000    /* 5000 uSecs - adjusted */
#define ICH_FLASH_ERASE_TIMEOUT              3000000 /* Up to 3 seconds - worst case */
#define ICH_FLASH_CYCLE_REPEAT_COUNT         10      /* 10 cycles */
#define ICH_FLASH_SEG_SIZE_256               256
#define ICH_FLASH_SEG_SIZE_4K                4096
#define ICH_FLASH_SEG_SIZE_8K                8192
#define ICH_FLASH_SEG_SIZE_64K               65536

#define ICH_CYCLE_READ                       0x0
#define ICH_CYCLE_RESERVED                   0x1
#define ICH_CYCLE_WRITE                      0x2
#define ICH_CYCLE_ERASE                      0x3

#define ICH_FLASH_GFPREG   0x0000
#define ICH_FLASH_HSFSTS   0x0004
#define ICH_FLASH_HSFCTL   0x0006
#define ICH_FLASH_FADDR    0x0008
#define ICH_FLASH_FDATA0   0x0010
#define ICH_FLASH_FRACC    0x0050
#define ICH_FLASH_FREG0    0x0054
#define ICH_FLASH_FREG1    0x0058
#define ICH_FLASH_FREG2    0x005C
#define ICH_FLASH_FREG3    0x0060
#define ICH_FLASH_FPR0     0x0074
#define ICH_FLASH_FPR1     0x0078
#define ICH_FLASH_SSFSTS   0x0090
#define ICH_FLASH_SSFCTL   0x0092
#define ICH_FLASH_PREOP    0x0094
#define ICH_FLASH_OPTYPE   0x0096
#define ICH_FLASH_OPMENU   0x0098

#define ICH_FLASH_REG_MAPSIZE      0x00A0
#define ICH_FLASH_SECTOR_SIZE      4096
#define ICH_GFPREG_BASE_MASK       0x1FFF
#define ICH_FLASH_LINEAR_ADDR_MASK 0x00FFFFFF
#define ICH_FLASH_SECT_ADDR_SHIFT  12

/* ICH8 GbE Flash Hardware Sequencing Flash Status Register bit breakdown */
/* Offset 04h HSFSTS */
union ich8_hws_flash_status {
    struct ich8_hsfsts {
        uint16_t flcdone        :1;   /* bit 0 Flash Cycle Done */
        uint16_t flcerr         :1;   /* bit 1 Flash Cycle Error */
        uint16_t dael           :1;   /* bit 2 Direct Access error Log */
        uint16_t berasesz       :2;   /* bit 4:3 Block/Sector Erase Size */
        uint16_t flcinprog      :1;   /* bit 5 flash SPI cycle in Progress */
        uint16_t reserved1      :2;   /* bit 13:6 Reserved */
        uint16_t reserved2      :6;   /* bit 13:6 Reserved */
        uint16_t fldesvalid     :1;   /* bit 14 Flash Descriptor Valid */
        uint16_t flockdn        :1;   /* bit 15 Flash Configuration Lock-Down */
    } hsf_status;
    uint16_t regval;
};

/* ICH8 GbE Flash Hardware Sequencing Flash control Register bit breakdown */
/* Offset 06h FLCTL */
union ich8_hws_flash_ctrl {
    struct ich8_hsflctl {
        uint16_t flcgo          :1;   /* 0 Flash Cycle Go */
        uint16_t flcycle        :2;   /* 2:1 Flash Cycle */
        uint16_t reserved       :5;   /* 7:3 Reserved  */
        uint16_t fldbcount      :2;   /* 9:8 Flash Data Byte Count */
        uint16_t flockdn        :6;   /* 15:10 Reserved */
    } hsf_ctrl;
    uint16_t regval;
};

/* ICH8 Flash Region Access Permissions */
union ich8_hws_flash_regacc {
    struct ich8_flracc {
        uint32_t grra           :8;   /* 0:7 GbE region Read Access */
        uint32_t grwa           :8;   /* 8:15 GbE region Write Access */
        uint32_t gmrag          :8;   /* 23:16 GbE Master Read Access Grant  */
        uint32_t gmwag          :8;   /* 31:24 GbE Master Write Access Grant */
    } hsf_flregacc;
    uint16_t regval;
};

/* Miscellaneous PHY bit definitions. */
#define PHY_PREAMBLE        0xFFFFFFFF
#define PHY_SOF             0x01
#define PHY_OP_READ         0x02
#define PHY_OP_WRITE        0x01
#define PHY_TURNAROUND      0x02
#define PHY_PREAMBLE_SIZE   32
#define MII_CR_SPEED_1000   0x0040
#define MII_CR_SPEED_100    0x2000
#define MII_CR_SPEED_10     0x0000
#define E1000_PHY_ADDRESS   0x01
#define PHY_AUTO_NEG_TIME   45  /* 4.5 Seconds */
#define PHY_FORCE_TIME      20  /* 2.0 Seconds */
#define PHY_REVISION_MASK   0xFFFFFFF0
#define DEVICE_SPEED_MASK   0x00000300  /* Device Ctrl Reg Speed Mask */
#define REG4_SPEED_MASK     0x01E0
#define REG9_SPEED_MASK     0x0300
#define ADVERTISE_10_HALF   0x0001
#define ADVERTISE_10_FULL   0x0002
#define ADVERTISE_100_HALF  0x0004
#define ADVERTISE_100_FULL  0x0008
#define ADVERTISE_1000_HALF 0x0010
#define ADVERTISE_1000_FULL 0x0020
#define AUTONEG_ADVERTISE_SPEED_DEFAULT 0x002F  /* Everything but 1000-Half */
#define AUTONEG_ADVERTISE_10_100_ALL    0x000F /* All 10/100 speeds*/
#define AUTONEG_ADVERTISE_10_ALL        0x0003 /* 10Mbps Full & Half speeds*/

/* ICP PCI Dev ID xxxx macros to calculate word offsets for IA, IPv4 and IPv6 */
#define EEPROM_MGMT_CONTROL_ICP_xxxx(device_num)  (((device_num) + 1) << 4)
#define EEPROM_INIT_CONTROL3_ICP_xxxx(device_num) ((((device_num) + 1) << 4) + 1)
#define EEPROM_IA_START_ICP_xxxx(device_num)      ((((device_num) + 1) << 4) + 2)
#define EEPROM_IPV4_START_ICP_xxxx(device_num)    ((((device_num) + 1) << 4) + 5)
#define EEPROM_IPV6_START_ICP_xxxx(device_num)    ((((device_num) + 1) << 4) + 7)
#define EEPROM_CHECKSUM_REG_ICP_xxxx                EEPROM_CHECKSUM_REG
#define PCI_CAP_ID_ST      0x09
#define PCI_ST_SMIA_OFFSET 0x04

#define E1000_IMC1     0x008D8  /* Interrupt Mask Clear 1 - RW */
#define E1000_IMC2     0x008F8  /* Interrupt Mask Clear 2 - RW */ 
#define E1000_82542_IMC1     E1000_IMC1
#define E1000_82542_IMC2     E1000_IMC2

#define E1000_NVM_K1_CONFIG 0x1B /* NVM K1 Config Word */
#define E1000_NVM_K1_ENABLE 0x1  /* NVM Enable K1 bit */

#define E1000_KMRNCTRLSTA_OFFSET		0x001F0000
#define E1000_KMRNCTRLSTA_OFFSET_SHIFT		16
#define E1000_KMRNCTRLSTA_REN			0x00200000
#define E1000_KMRNCTRLSTA_DIAG_OFFSET		0x3    /* Diagnostic */
#define E1000_KMRNCTRLSTA_TIMEOUTS		0x4    /* Timeouts */
#define E1000_KMRNCTRLSTA_INBAND_PARAM		0x9    /* InBand Parameters */
#define E1000_KMRNCTRLSTA_DIAG_NELPBK		0x1000 /* Loopback mode */
#define E1000_KMRNCTRLSTA_K1_CONFIG		0x7
#define E1000_KMRNCTRLSTA_K1_ENABLE		0x0002


/* Extended Configuration Control and Size */
#define E1000_EXTCNF_CTRL_MDIO_SW_OWNERSHIP      0x00000020
#define E1000_EXTCNF_CTRL_LCD_WRITE_ENABLE       0x00000001
#define E1000_EXTCNF_CTRL_OEM_WRITE_ENABLE       0x00000008
#define E1000_EXTCNF_CTRL_SWFLAG                 0x00000020
#define E1000_EXTCNF_SIZE_EXT_PCIE_LENGTH_MASK   0x00FF0000
#define E1000_EXTCNF_SIZE_EXT_PCIE_LENGTH_SHIFT          16
#define E1000_EXTCNF_CTRL_EXT_CNF_POINTER_MASK   0x0FFF0000
#define E1000_EXTCNF_CTRL_EXT_CNF_POINTER_SHIFT          16

/* SMBus Control Phy Register */
#define CV_SMB_CTRL             PHY_REG(769, 23)
#define CV_SMB_CTRL_FORCE_SMBUS 0x0001

/* I218 Ultra Low Power Configuration 1 Register */
#define I218_ULP_CONFIG1                PHY_REG(779, 16)
#define I218_ULP_CONFIG1_START          0x0001 /* Start auto ULP config */
#define I218_ULP_CONFIG1_IND            0x0004 /* Pwr up from ULP indication */
#define I218_ULP_CONFIG1_STICKY_ULP     0x0010 /* Set sticky ULP mode */
#define I218_ULP_CONFIG1_INBAND_EXIT    0x0020 /* Inband on ULP exit */
#define I218_ULP_CONFIG1_WOL_HOST       0x0040 /* WoL Host on ULP exit */
#define I218_ULP_CONFIG1_RESET_TO_SMBUS 0x0100 /* Reset to SMBus mode */
/* enable ULP even if when phy powered down via lanphypc */
#define I218_ULP_CONFIG1_EN_ULP_LANPHYPC        0x0400
/* disable clear of sticky ULP on PERST */
#define I218_ULP_CONFIG1_DIS_CLR_STICKY_ON_PERST        0x0800
#define I218_ULP_CONFIG1_DISABLE_SMB_PERST      0x1000 /* Disable on PERST# */

/* Hanksville definitions */
#define HV_INTC_FC_PAGE_START   768

#define HV_SCC_UPPER            PHY_REG(778, 16) /* Single Collision Count */
#define HV_SCC_LOWER            PHY_REG(778, 17)
#define HV_ECOL_UPPER           PHY_REG(778, 18) /* Excessive Collision Count */
#define HV_ECOL_LOWER           PHY_REG(778, 19)
#define HV_MCC_UPPER            PHY_REG(778, 20) /* Multiple Collision Count */
#define HV_MCC_LOWER            PHY_REG(778, 21)
#define HV_LATECOL_UPPER        PHY_REG(778, 23) /* Late Collision Count */
#define HV_LATECOL_LOWER        PHY_REG(778, 24)
#define HV_COLC_UPPER           PHY_REG(778, 25) /* Collision Count */
#define HV_COLC_LOWER           PHY_REG(778, 26)
#define HV_DC_UPPER             PHY_REG(778, 27) /* Defer Count */
#define HV_DC_LOWER             PHY_REG(778, 28)
#define HV_TNCRS_UPPER          PHY_REG(778, 29) /* Transmit with no CRS */
#define HV_TNCRS_LOWER          PHY_REG(778, 30)

/* OEM Bits Phy Register */
#define HV_OEM_BITS		PHY_REG(768, 25)
#define HV_OEM_BITS_LPLU	0x0004 /* Low Power Link Up */
#define HV_OEM_BITS_GBE_DIS	0x0040 /* Gigabit Disable */
#define HV_OEM_BITS_RESTART_AN	0x0400 /* Restart Auto-negotiation */

#define HV_MUX_DATA_CTRL               PHY_REG(776, 16)
#define HV_MUX_DATA_CTRL_GEN_TO_MAC    0x0400
#define HV_MUX_DATA_CTRL_FORCE_SPEED   0x0004

#define HV_KMRN_MODE_CTRL	PHY_REG(769, 16)
#define HV_KMRN_MDIO_SLOW	0x0400

/* PHY Power Management Control */
#define HV_PM_CTRL              PHY_REG(770, 17)
#define HV_PM_CTRL_K1_CLK_REQ           0x200
#define HV_PM_CTRL_K1_ENABLE            0x4000

/* I217 definitions */
#define I2_DFT_CTRL		PHY_REG(769, 20)
#define I2_SMBUS_CTRL		PHY_REG(769, 23)
#define I2_MODE_CTRL		HV_KMRN_MODE_CTRL
#define I2_PCIE_POWER_CTRL	IGP3_KMRN_POWER_MNG_CTRL

/* FEXTNVM registers */
#define E1000_FEXTNVM7                          0xe4UL
#define E1000_FEXTNVM7_SIDE_CLK_UNGATE          0x04UL
#define E1000_FEXTNVM7_DISABLE_SMB_PERST        0x00000020
#define E1000_FEXTNVM9                          0x5bb4UL
#define E1000_FEXTNVM9_IOSFSB_CLKGATE_DIS       0x0800UL
#define E1000_FEXTNVM9_IOSFSB_CLKREQ_DIS        0x1000UL
#define E1000_FEXTNVM11                         0x05bbc
#define E1000_FEXTNVM11_DISABLE_MULR_FIX        0x00002000

/* BM/HV Specific Registers */
#define BM_PORT_CTRL_PAGE                 769
#define BM_PCIE_PAGE                      770
#define BM_WUC_PAGE                       800
#define BM_WUC_ADDRESS_OPCODE             0x11
#define BM_WUC_DATA_OPCODE                0x12
#define BM_WUC_ENABLE_PAGE                BM_PORT_CTRL_PAGE
#define BM_WUC_ENABLE_REG                 17
#define BM_WUC_ENABLE_BIT                 (1 << 2)
#define BM_WUC_HOST_WU_BIT                (1 << 4)

/* BM PHY Copper Specific Status */
#define BM_CS_STATUS                      17
#define BM_CS_STATUS_ENERGY_DETECT        0x0010 /* Energy Detect Status */
#define BM_CS_STATUS_LINK_UP              0x0400
#define BM_CS_STATUS_RESOLVED             0x0800
#define BM_CS_STATUS_SPEED_MASK           0xC000
#define BM_CS_STATUS_SPEED_1000           0x8000

/* 82577 Mobile Phy Status Register */
#define HV_M_STATUS                       26
#define HV_M_STATUS_AUTONEG_COMPLETE      0x1000
#define HV_M_STATUS_SPEED_MASK            0x0300
#define HV_M_STATUS_SPEED_1000            0x0200
#define HV_M_STATUS_LINK_UP               0x0040

/* Inband Control */
#define I217_INBAND_CTRL				PHY_REG(770, 18)
#define I217_INBAND_CTRL_LINK_STAT_TX_TIMEOUT_MASK	0x3F00
#define I217_INBAND_CTRL_LINK_STAT_TX_TIMEOUT_SHIFT	8

/* PHY Timeouts */
#define E1000_PHY_TIMEOUTS_REG				PHY_REG(770, 21)
#define E1000_PHY_TIMEOUTS_K1_EXIT_TO_MASK		0x0FC0

/* PHY Low Power Idle Control */
#define I82579_LPI_CTRL				PHY_REG(772, 20)
#define I82579_LPI_CTRL_ENABLE_MASK		0x6000
#define I82579_LPI_CTRL_FORCE_PLL_LOCK_COUNT	0x80

/* EMI Registers */
#define I82579_EMI_ADDR         0x10
#define I82579_EMI_DATA         0x11
#define I82579_LPI_UPDATE_TIMER 0x4805	/* in 40ns units + 40 ns base value */
#define I82579_MSE_THRESHOLD	0x084F	/* Mean Square Error Threshold */
#define I82579_MSE_LINK_DOWN	0x2411	/* MSE count before dropping link */

/* INVM Registers for i210 */
#define E1000_INVM_DATA_REG(reg)		(0x12120 + 4*(reg))
#define INVM_SIZE				64 /* Number of INVM Data Registers */

/* NVM offset defaults for i211 */
#define NVM_INIT_CTRL_2_DEFAULT_I211	0x7243
#define NVM_INIT_CTRL_4_DEFAULT_I211	0x00C1
#define NVM_LED_1_CFG_DEFAULT_I211	0x0184
#define NVM_LED_0_2_CFG_DEFAULT_I211	0x200C
#define NVM_RESERVED_WORD		0xFFFF

#define INVM_DWORD_TO_RECORD_TYPE(dword)	((dword) & 0x7)
#define INVM_DWORD_TO_WORD_ADDRESS(dword)	(((dword) & 0x0000FE00) >> 9)
#define INVM_DWORD_TO_WORD_DATA(dword)		(((dword) & 0xFFFF0000) >> 16)

#define INVM_UNINITIALIZED_STRUCTURE		0x0
#define INVM_WORD_AUTOLOAD_STRUCTURE		0x1
#define INVM_CSR_AUTOLOAD_STRUCTURE		0x2
#define INVM_PHY_REGISTER_AUTOLOAD_STRUCTURE	0x3
#define INVM_RSA_KEY_SHA256_STRUCTURE		0x4
#define INVM_INVALIDATED_STRUCTURE		0x5

#define INVM_RSA_KEY_SHA256_DATA_SIZE_IN_DWORDS	8
#define INVM_CSR_AUTOLOAD_DATA_SIZE_IN_DWORDS	1

#define PHY_UPPER_SHIFT                   21
#define BM_PHY_REG(page, reg) \
        (((reg) & MAX_PHY_REG_ADDRESS) |\
         (((page) & 0xFFFF) << PHY_PAGE_SHIFT) |\
         (((reg) & ~MAX_PHY_REG_ADDRESS) << (PHY_UPPER_SHIFT - PHY_PAGE_SHIFT)))
#define BM_PHY_REG_PAGE(offset) \
        ((uint16_t)(((offset) >> PHY_PAGE_SHIFT) & 0xFFFF))
#define BM_PHY_REG_NUM(offset) \
        ((uint16_t)(((offset) & MAX_PHY_REG_ADDRESS) |\
         (((offset) >> (PHY_UPPER_SHIFT - PHY_PAGE_SHIFT)) &\
                ~MAX_PHY_REG_ADDRESS)))

/* SFP modules ID memory locations */
#define E1000_SFF_IDENTIFIER_OFFSET     0x00
#define E1000_SFF_IDENTIFIER_SFF        0x02
#define E1000_SFF_IDENTIFIER_SFP        0x03

#define E1000_SFF_ETH_FLAGS_OFFSET      0x06
/* Flags for SFP modules compatible with ETH up to 1Gb */
struct sfp_e1000_flags {
        uint8_t e1000_base_sx:1;
        uint8_t e1000_base_lx:1;
        uint8_t e1000_base_cx:1;
        uint8_t e1000_base_t:1;
        uint8_t e100_base_lx:1;
        uint8_t e100_base_fx:1;
        uint8_t e10_base_bx10:1;
        uint8_t e10_base_px:1;
};

/* Vendor OUIs: format of OUI is 0x[byte0][byte1][byte2][00] */
#define E1000_SFF_VENDOR_OUI_TYCO       0x00407600
#define E1000_SFF_VENDOR_OUI_FTL        0x00906500
#define E1000_SFF_VENDOR_OUI_AVAGO      0x00176A00
#define E1000_SFF_VENDOR_OUI_INTEL      0x001B2100

#endif /* _EM_HW_H_ */

#define EM_MAX_TXD_82543		256
#define EM_MAX_TXD			512
#define EM_MAX_RXD_82543		256
#define EM_MAX_RXD			256
#define MAX_INTS_PER_SEC	8000
#define DEFAULT_ITR		1000000000/(MAX_INTS_PER_SEC * 256)
#define EM_TIDV				64
#define EM_TADV				64
#define EM_RDTR				0
#define EM_RADV				64
#define EM_TX_TIMEOUT			5	/* set to 5 seconds */
#define EM_TX_OP_THRESHOLD		(sc->num_tx_desc / 32)
#define DO_AUTO_NEG			1
#define WAIT_FOR_AUTO_NEG_DEFAULT	0
#define AUTONEG_ADV_DEFAULT	(ADVERTISE_10_HALF | ADVERTISE_10_FULL | \
				 ADVERTISE_100_HALF | ADVERTISE_100_FULL | \
				 ADVERTISE_1000_FULL)
#define EM_MMBA				0x0010 /* Mem base address */
#define EM_FLASH			0x0014 /* Flash memory on ICH8 */
#define EM_ROUNDUP(size, unit) (((size) + (unit) - 1) & ~((unit) - 1))
#define EM_SMARTSPEED_DOWNSHIFT		3
#define EM_SMARTSPEED_MAX		15
#define MAX_NUM_MULTICAST_ADDRESSES	128
#define PCICFG_DESC_RING_STATUS		0xe4
#define FLUSH_DESC_REQUIRED		0x100
#define EM_DBA_ALIGN			128
#define SPEED_MODE_BIT (1<<21)		/* On PCI-E MACs only */
#define DEBUG_INIT	0
#define DEBUG_IOCTL	0
#define DEBUG_HW	0
#define INIT_DEBUGOUT(S)		if (DEBUG_INIT)  printf(S "\n")
#define INIT_DEBUGOUT1(S, A)		if (DEBUG_INIT)  printf(S "\n", A)
#define INIT_DEBUGOUT2(S, A, B)		if (DEBUG_INIT)  printf(S "\n", A, B)
#define IOCTL_DEBUGOUT(S)		if (DEBUG_IOCTL) printf(S "\n")
#define IOCTL_DEBUGOUT1(S, A)		if (DEBUG_IOCTL) printf(S "\n", A)
#define IOCTL_DEBUGOUT2(S, A, B)	if (DEBUG_IOCTL) printf(S "\n", A, B)
#define HW_DEBUGOUT(S)			if (DEBUG_HW) printf(S "\n")
#define HW_DEBUGOUT1(S, A)		if (DEBUG_HW) printf(S "\n", A)
#define HW_DEBUGOUT2(S, A, B)		if (DEBUG_HW) printf(S "\n", A, B)
#define EM_RXBUFFER_2048	2048
#define EM_RXBUFFER_4096	4096
#define EM_RXBUFFER_8192	8192
#define EM_RXBUFFER_16384	16384
#define EM_MCLBYTES		(EM_RXBUFFER_2048 + ETHER_ALIGN)
#define EM_MAX_SCATTER		64
#define EM_TSO_SIZE		65535
#define EM_TSO_SEG_SIZE		4096	/* Max dma segment size */
#define FOREACH_QUEUE(_sc, _que)				\
	for ((_que) = (_sc)->queues;				\
	     (_que) < ((_sc)->queues + (_sc)->num_queues);	\
	     (_que)++)

#include "emsoft.h"


static const uint16_t 
em_igp_cable_length_table[IGP01E1000_AGC_LENGTH_TABLE_SIZE] =
    {5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 10, 10, 10, 10, 10, 10, 10, 20, 20, 20, 20, 20, 25, 25, 25,
    25, 25, 25, 25, 30, 30, 30, 30, 40, 40, 40, 40, 40, 40, 40, 40,
    40, 50, 50, 50, 50, 50, 50, 50, 60, 60, 60, 60, 60, 60, 60, 60,
    60, 70, 70, 70, 70, 70, 70, 80, 80, 80, 80, 80, 80, 90, 90, 90,
    90, 90, 90, 90, 90, 90, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100,
    100, 100, 100, 100, 110, 110, 110, 110, 110, 110, 110, 110, 110, 110, 110,
    110,
    110, 110, 110, 110, 110, 110, 120, 120, 120, 120, 120, 120, 120, 120, 120,
    120};

static const uint16_t 
em_igp_2_cable_length_table[IGP02E1000_AGC_LENGTH_TABLE_SIZE] =
    {0, 0, 0, 0, 0, 0, 0, 0, 3, 5, 8, 11, 13, 16, 18, 21,
    0, 0, 0, 3, 6, 10, 13, 16, 19, 23, 26, 29, 32, 35, 38, 41,
    6, 10, 14, 18, 22, 26, 30, 33, 37, 41, 44, 48, 51, 54, 58, 61,
    21, 26, 31, 35, 40, 44, 49, 53, 57, 61, 65, 68, 72, 75, 79, 82,
    40, 45, 51, 56, 61, 66, 70, 75, 79, 83, 87, 91, 94, 98, 101, 104,
    60, 66, 72, 77, 82, 87, 92, 96, 100, 104, 108, 111, 114, 117, 119, 121,
    83, 89, 95, 100, 105, 109, 113, 116, 119, 122, 124, 104, 109, 114, 118,
    121, 124};


static int32_t em_set_phy_type(struct em_hw *hw);
static void em_phy_init_script(struct em_hw *hw);
static int32_t em_set_mac_type(struct em_hw *hw);
static int32_t em_set_sfp_media_type_82575(struct em_hw *hw);
static void em_set_media_type(struct em_hw *hw);
static int32_t em_reset_hw(struct em_hw *hw);
static void em_initialize_hardware_bits(struct em_softc *sc);
static void em_toggle_lanphypc_pch_lpt(struct em_hw *hw);
static int em_disable_ulp_lpt_lp(struct em_hw *hw, bool force);
static int em_reconfigure_k1_exit_timeout(struct em_hw *hw);
static int32_t em_init_hw(struct em_softc *sc);
static int32_t em_adjust_serdes_amplitude(struct em_hw *hw);
static int32_t em_setup_link(struct em_hw *hw);
static void em_power_up_serdes_link_82575(struct em_hw *hw);
static int32_t em_setup_fiber_serdes_link(struct em_hw *hw);
static int32_t em_copper_link_preconfig(struct em_hw *hw);
static int32_t em_copper_link_igp_setup(struct em_hw *hw);
static int32_t em_copper_link_ggp_setup(struct em_hw *hw);
static int32_t em_copper_link_mgp_setup(struct em_hw *hw);
static int32_t em_copper_link_82577_setup(struct em_hw *hw);
static int32_t em_copper_link_82580_setup(struct em_hw *hw);
static int32_t em_copper_link_rtl8211_setup(struct em_hw *hw);
static int32_t em_copper_link_autoneg(struct em_hw *hw);
static int32_t em_copper_link_postconfig(struct em_hw *hw);
static int32_t em_setup_copper_link(struct em_hw *hw);
static int32_t em_configure_kmrn_for_10_100(struct em_hw *hw, uint16_t duplex);
static int32_t em_configure_kmrn_for_1000(struct em_hw *hw);
static int32_t em_phy_setup_autoneg(struct em_hw *hw);
static int32_t em_phy_force_speed_duplex(struct em_hw *hw);
static void em_config_collision_dist(struct em_hw *hw);
static int32_t em_config_mac_to_phy(struct em_hw *hw);
static int32_t em_force_mac_fc(struct em_hw *hw);
static int32_t em_config_fc_after_link_up(struct em_hw *hw);
static int32_t em_check_for_link(struct em_hw *hw);
static int32_t em_get_pcs_speed_and_duplex_82575(struct em_hw *hw, uint16_t *speed, uint16_t *duplex);
static int32_t em_get_speed_and_duplex(struct em_hw *hw, uint16_t *speed, uint16_t *duplex);
static int32_t em_wait_autoneg(struct em_hw *hw);
static void em_raise_mdi_clk(struct em_hw *hw, uint32_t *ctrl);
static void em_lower_mdi_clk(struct em_hw *hw, uint32_t *ctrl);
static void em_shift_out_mdi_bits(struct em_hw *hw, uint32_t data, uint16_t count);
static uint16_t em_shift_in_mdi_bits(struct em_hw *hw);
static int32_t em_swfw_sync_acquire(struct em_hw *hw, uint16_t mask);
static void em_swfw_sync_release(struct em_hw *hw, uint16_t mask);
static int32_t em_access_phy_wakeup_reg_bm(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data, boolean_t read);
static int32_t em_access_phy_debug_regs_hv(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data, boolean_t read);
static int32_t em_access_phy_reg_hv(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data, boolean_t read);
static int32_t em_read_phy_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data);
static int32_t em_read_phy_reg_ex(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data);
static int32_t em_write_phy_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t phy_data);
static int32_t em_write_phy_reg_ex(struct em_hw *hw, uint32_t reg_addr, uint16_t phy_data);
static int32_t em_read_kmrn_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t *data);
static int32_t em_write_kmrn_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t data);
static int em_sgmii_uses_mdio_82575(struct em_hw *hw);
static int32_t em_read_phy_reg_i2c(struct em_hw *hw, uint32_t offset, uint16_t *data);
static int32_t em_write_phy_reg_i2c(struct em_hw *hw, uint32_t offset, uint16_t data);
static int32_t em_read_sfp_data_byte(struct em_hw *hw, uint16_t offset, uint8_t *data);
static int32_t em_phy_hw_reset(struct em_hw *hw);
static int32_t em_oem_bits_config_pchlan(struct em_hw *hw, boolean_t d0_state);
static int32_t em_phy_reset(struct em_hw *hw);
static int32_t em_kumeran_lock_loss_workaround(struct em_hw *hw);
static int32_t em_match_gig_phy(struct em_hw *hw);
static int32_t em_detect_gig_phy(struct em_hw *hw);
static int32_t em_phy_reset_dsp(struct em_hw *hw);
static int32_t em_init_eeprom_params(struct em_hw *hw);
static void em_raise_ee_clk(struct em_hw *hw, uint32_t *eecd);
static void em_lower_ee_clk(struct em_hw *hw, uint32_t *eecd);
static void em_shift_out_ee_bits(struct em_hw *hw, uint16_t data, uint16_t count);
static uint16_t em_shift_in_ee_bits(struct em_hw *hw, uint16_t count);
static int32_t em_acquire_eeprom(struct em_hw *hw);
static void em_standby_eeprom(struct em_hw *hw);
static void em_release_eeprom(struct em_hw *hw);
static int32_t em_spi_eeprom_ready(struct em_hw *hw);
static int32_t em_read_eeprom(struct em_hw *hw, uint16_t offset, uint16_t words, uint16_t *data);
static int32_t em_read_eeprom_eerd(struct em_hw *hw, uint16_t offset, uint16_t words, uint16_t *data);
static int32_t em_poll_eerd_eewr_done(struct em_hw *hw, int eerd);
static boolean_t em_is_onboard_nvm_eeprom(struct em_hw *hw);
static boolean_t em_get_flash_presence_i210(struct em_hw *hw);
static int32_t em_validate_eeprom_checksum(struct em_hw *hw);
static int32_t em_update_eeprom_checksum(struct em_hw *hw);
static int32_t em_write_eeprom(struct em_hw *hw, uint16_t offset, uint16_t words, uint16_t *data);
static int32_t em_read_part_num(struct em_hw *hw, uint32_t *part_num);
static int32_t em_read_mac_addr(struct em_hw *hw);
static int32_t em_phy_no_cable_workaround(struct em_hw *hw);
static void em_init_rx_addrs(struct em_hw *hw);
static void em_rar_set(struct em_hw *hw, uint8_t *addr, uint32_t index);
static void em_clear_vfta(struct em_hw *hw);
static void em_clear_vfta_i350(struct em_hw *hw);
static int32_t em_id_led_init(struct em_hw *hw);
static void em_clear_hw_cntrs(struct em_hw *hw);
static void em_get_bus_info(struct em_hw *hw);
static void em_write_reg_io(struct em_hw *hw, uint32_t offset, uint32_t value);
static int32_t em_get_cable_length(struct em_hw *hw, uint16_t *min_length, uint16_t *max_length);
static int32_t em_check_downshift(struct em_hw *hw);
static int32_t em_config_dsp_after_link_change(struct em_hw *hw, boolean_t link_up);
static int32_t em_set_phy_mode(struct em_hw *hw);
static int32_t em_set_d3_lplu_state(struct em_hw *hw, boolean_t active);
static int32_t em_set_d0_lplu_state(struct em_hw *hw, boolean_t active);
static int32_t em_set_lplu_state_pchlan(struct em_hw *hw, boolean_t active);
static int32_t em_set_vco_speed(struct em_hw *hw);
static int32_t em_host_if_read_cookie(struct em_hw *hw, uint8_t *buffer);
static int32_t em_mng_enable_host_if(struct em_hw *hw);
static boolean_t em_check_mng_mode(struct em_hw *hw);
static uint8_t em_calculate_mng_checksum(char *buffer, uint32_t length);
static boolean_t em_enable_tx_pkt_filtering(struct em_hw *hw);
static int32_t em_polarity_reversal_workaround(struct em_hw *hw);
static void em_set_pci_express_master_disable(struct em_hw *hw);
static int32_t em_disable_pciex_master(struct em_hw *hw);
static int32_t em_get_auto_rd_done(struct em_hw *hw);
static int32_t em_get_phy_cfg_done(struct em_hw *hw);
static int32_t em_get_hw_eeprom_semaphore(struct em_hw *hw);
static void em_put_hw_eeprom_semaphore(struct em_hw *hw);
static int32_t em_get_software_semaphore(struct em_hw *hw);
static void em_release_software_semaphore(struct em_hw *hw);
static int32_t em_check_phy_reset_block(struct em_hw *hw);
static int32_t em_set_pci_ex_no_snoop(struct em_hw *hw, uint32_t no_snoop);
static int32_t em_get_software_flag(struct em_hw *hw);
static void em_release_software_flag(struct em_hw *hw);
static int32_t em_valid_nvm_bank_detect_ich8lan(struct em_hw *hw, uint32_t *bank);
static int32_t em_read_eeprom_spt(struct em_hw *hw, uint16_t offset, uint16_t words, uint16_t *data);
static int32_t em_read_eeprom_ich8(struct em_hw *hw, uint16_t offset, uint16_t words, uint16_t *data);
static int32_t em_ich8_cycle_init(struct em_hw *hw);
static int32_t em_ich8_flash_cycle(struct em_hw *hw, uint32_t timeout);
static int32_t em_read_ich8_data(struct em_hw *hw, uint32_t index, uint32_t size, uint16_t *data);
static int32_t em_read_ich8_data32(struct em_hw *hw, uint32_t offset, uint32_t *data);
static int32_t em_read_ich8_byte(struct em_hw *hw, uint32_t index, uint8_t *data);
static int32_t em_read_ich8_dword(struct em_hw *hw, uint32_t index, uint32_t *data);
static int32_t em_read_ich8_word(struct em_hw *hw, uint32_t index, uint16_t *data);
static int32_t em_read_invm_i210(struct em_hw *hw, uint16_t offset, uint16_t words, uint16_t *data);
static int32_t em_read_invm_word_i210(struct em_hw *hw, uint16_t address, uint16_t *data);
static int32_t em_init_lcd_from_nvm_config_region(struct em_hw *hw, uint32_t cnf_base_addr, uint32_t cnf_size);
static int32_t em_init_lcd_from_nvm(struct em_hw *hw);
static int32_t em_set_pciex_completion_timeout(struct em_hw *hw);
static int32_t em_set_mdio_slow_mode_hv(struct em_hw *hw);
static int32_t em_hv_phy_workarounds_ich8lan(struct em_hw *hw);
static int32_t em_link_stall_workaround_hv(struct em_hw *hw);
static int32_t em_k1_gig_workaround_hv(struct em_hw *hw, boolean_t link);
static int32_t em_k1_workaround_lv(struct em_hw *hw);
static int32_t em_k1_workaround_lpt_lp(struct em_hw *hw, boolean_t link);
static void em_gate_hw_phy_config_ich8lan(struct em_hw *hw, boolean_t gate);
static int32_t em_configure_k1_ich8lan(struct em_hw *hw, boolean_t k1_enable);
static int32_t em_lv_phy_workarounds_ich8lan(struct em_hw *hw);
static int32_t em_set_eee_i350(struct em_hw *hw);
static int32_t em_set_eee_pchlan(struct em_hw *hw);
static int32_t em_initialize_M88E1512_phy(struct em_hw *hw);
static uint32_t em_translate_82542_register(uint32_t reg);
static int em_hardware_init(struct em_softc *sc);
static void em_initialize_transmit_unit(struct em_softc *sc);
static void em_initialize_receive_unit(struct em_softc *sc);
static void em_disable_intr(struct em_softc *sc);
static void em_write_pci_cfg(struct em_hw *hw, uint32_t reg, uint16_t *value);
static void em_read_pci_cfg(struct em_hw *hw, uint32_t reg, uint16_t *value);
static void em_pci_set_mwi(struct em_hw *hw);
static void em_pci_clear_mwi(struct em_hw *hw);
static int32_t em_read_pcie_cap_reg(struct em_hw *hw, uint32_t reg, uint16_t *value);
static void em_disable_aspm(struct em_softc *sc);
static void em_flush_tx_ring(struct em_queue *que);
static void em_flush_rx_ring(struct em_queue *que);
static void em_flush_desc_rings(struct em_softc *sc);

static int32_t
em_set_phy_type(struct em_hw *hw)
{
	DEBUGFUNC("em_set_phy_type");

	if (hw->mac_type == em_undefined)
		return -E1000_ERR_PHY_TYPE;

	switch (hw->phy_id) {
	case M88E1000_E_PHY_ID:
	case M88E1000_I_PHY_ID:
	case M88E1011_I_PHY_ID:
	case M88E1111_I_PHY_ID:
	case M88E1112_E_PHY_ID:
	case M88E1543_E_PHY_ID:
	case M88E1512_E_PHY_ID:
	case I210_I_PHY_ID:
	case I347AT4_E_PHY_ID:
		hw->phy_type = em_phy_m88;
		break;
	case IGP01E1000_I_PHY_ID:
		if (hw->mac_type == em_82541 ||
		    hw->mac_type == em_82541_rev_2 ||
		    hw->mac_type == em_82547 ||
		    hw->mac_type == em_82547_rev_2) {
			hw->phy_type = em_phy_igp;
			break;
		}
	case IGP03E1000_E_PHY_ID:
	case IGP04E1000_E_PHY_ID:
		hw->phy_type = em_phy_igp_3;
		break;
	case IFE_E_PHY_ID:
	case IFE_PLUS_E_PHY_ID:
	case IFE_C_E_PHY_ID:
		hw->phy_type = em_phy_ife;
		break;
	case M88E1141_E_PHY_ID:
		hw->phy_type = em_phy_oem;
		break;
	case I82577_E_PHY_ID:
		hw->phy_type = em_phy_82577;
		break;
	case I82578_E_PHY_ID:
		hw->phy_type = em_phy_82578;
		break;
	case I82579_E_PHY_ID:
		hw->phy_type = em_phy_82579;
		break;
	case I217_E_PHY_ID:
		hw->phy_type = em_phy_i217;
		break;
	case I82580_I_PHY_ID:
	case I350_I_PHY_ID:
		hw->phy_type = em_phy_82580;
		break;
	case RTL8211_E_PHY_ID:
		hw->phy_type = em_phy_rtl8211;
		break;
	case BME1000_E_PHY_ID:
		if (hw->phy_revision == 1) {
			hw->phy_type = em_phy_bm;
			break;
		}
		/* FALLTHROUGH */
	case GG82563_E_PHY_ID:
		if (hw->mac_type == em_80003es2lan) {
			hw->phy_type = em_phy_gg82563;
			break;
		}
		/* FALLTHROUGH */
	default:
		/* Should never have loaded on this device */
		hw->phy_type = em_phy_undefined;
		return -E1000_ERR_PHY_TYPE;
	}

	return E1000_SUCCESS;
}

static void
em_phy_init_script(struct em_hw *hw)
{
	uint16_t phy_saved_data;
	DEBUGFUNC("em_phy_init_script");

	if (hw->phy_init_script) {
		msec_delay(20);
		/*
		 * Save off the current value of register 0x2F5B to be
		 * restored at the end of this routine.
		 */
		em_read_phy_reg(hw, 0x2F5B, &phy_saved_data);

		/* Disabled the PHY transmitter */
		em_write_phy_reg(hw, 0x2F5B, 0x0003);
		msec_delay(20);
		em_write_phy_reg(hw, 0x0000, 0x0140);
		msec_delay(5);

		switch (hw->mac_type) {
		case em_82541:
		case em_82547:
			em_write_phy_reg(hw, 0x1F95, 0x0001);
			em_write_phy_reg(hw, 0x1F71, 0xBD21);
			em_write_phy_reg(hw, 0x1F79, 0x0018);
			em_write_phy_reg(hw, 0x1F30, 0x1600);
			em_write_phy_reg(hw, 0x1F31, 0x0014);
			em_write_phy_reg(hw, 0x1F32, 0x161C);
			em_write_phy_reg(hw, 0x1F94, 0x0003);
			em_write_phy_reg(hw, 0x1F96, 0x003F);
			em_write_phy_reg(hw, 0x2010, 0x0008);
			break;
		case em_82541_rev_2:
		case em_82547_rev_2:
			em_write_phy_reg(hw, 0x1F73, 0x0099);
			break;
		default:
			break;
		}

		em_write_phy_reg(hw, 0x0000, 0x3300);
		msec_delay(20);

		/* Now enable the transmitter */
		em_write_phy_reg(hw, 0x2F5B, phy_saved_data);

		if (hw->mac_type == em_82547) {
			uint16_t fused, fine, coarse;
			/* Move to analog registers page */
			em_read_phy_reg(hw, 
			    IGP01E1000_ANALOG_SPARE_FUSE_STATUS, &fused);

			if (!(fused & IGP01E1000_ANALOG_SPARE_FUSE_ENABLED)) {
				em_read_phy_reg(hw, 
				    IGP01E1000_ANALOG_FUSE_STATUS, &fused);

				fine = fused &
				    IGP01E1000_ANALOG_FUSE_FINE_MASK;
				coarse = fused &
				    IGP01E1000_ANALOG_FUSE_COARSE_MASK;

				if (coarse > 
				    IGP01E1000_ANALOG_FUSE_COARSE_THRESH) {
					coarse -= 
					    IGP01E1000_ANALOG_FUSE_COARSE_10;
					fine -= 
					    IGP01E1000_ANALOG_FUSE_FINE_1;
				} else if (coarse == 
				    IGP01E1000_ANALOG_FUSE_COARSE_THRESH)
					fine -= IGP01E1000_ANALOG_FUSE_FINE_10;

				fused = (fused & 
				    IGP01E1000_ANALOG_FUSE_POLY_MASK) |
				    (fine & 
				    IGP01E1000_ANALOG_FUSE_FINE_MASK) |
				    (coarse & 
				    IGP01E1000_ANALOG_FUSE_COARSE_MASK);

				em_write_phy_reg(hw, 
				    IGP01E1000_ANALOG_FUSE_CONTROL, 
				    fused);

				em_write_phy_reg(hw, 
				    IGP01E1000_ANALOG_FUSE_BYPASS,
				    IGP01E1000_ANALOG_FUSE_ENABLE_SW_CONTROL);
			}
		}
	}
}

static int32_t
em_set_mac_type(struct em_hw *hw)
{
	DEBUGFUNC("em_set_mac_type");

	switch (hw->device_id) {
	case E1000_DEV_ID_82542:
		switch (hw->revision_id) {
		case E1000_82542_2_0_REV_ID:
			hw->mac_type = em_82542_rev2_0;
			break;
		case E1000_82542_2_1_REV_ID:
			hw->mac_type = em_82542_rev2_1;
			break;
		default:
			/* Invalid 82542 revision ID */
			return -E1000_ERR_MAC_TYPE;
		}
		break;
	case E1000_DEV_ID_82543GC_FIBER:
	case E1000_DEV_ID_82543GC_COPPER:
		hw->mac_type = em_82543;
		break;
	case E1000_DEV_ID_82544EI_COPPER:
	case E1000_DEV_ID_82544EI_FIBER:
	case E1000_DEV_ID_82544GC_COPPER:
	case E1000_DEV_ID_82544GC_LOM:
		hw->mac_type = em_82544;
		break;
	case E1000_DEV_ID_82540EM:
	case E1000_DEV_ID_82540EM_LOM:
	case E1000_DEV_ID_82540EP:
	case E1000_DEV_ID_82540EP_LOM:
	case E1000_DEV_ID_82540EP_LP:
		hw->mac_type = em_82540;
		break;
	case E1000_DEV_ID_82545EM_COPPER:
	case E1000_DEV_ID_82545EM_FIBER:
		hw->mac_type = em_82545;
		break;
	case E1000_DEV_ID_82545GM_COPPER:
	case E1000_DEV_ID_82545GM_FIBER:
	case E1000_DEV_ID_82545GM_SERDES:
		hw->mac_type = em_82545_rev_3;
		break;
	case E1000_DEV_ID_82546EB_COPPER:
	case E1000_DEV_ID_82546EB_FIBER:
	case E1000_DEV_ID_82546EB_QUAD_COPPER:
		hw->mac_type = em_82546;
		break;
	case E1000_DEV_ID_82546GB_COPPER:
	case E1000_DEV_ID_82546GB_FIBER:
	case E1000_DEV_ID_82546GB_SERDES:
	case E1000_DEV_ID_82546GB_PCIE:
	case E1000_DEV_ID_82546GB_QUAD_COPPER:
	case E1000_DEV_ID_82546GB_QUAD_COPPER_KSP3:
	case E1000_DEV_ID_82546GB_2:
		hw->mac_type = em_82546_rev_3;
		break;
	case E1000_DEV_ID_82541EI:
	case E1000_DEV_ID_82541EI_MOBILE:
	case E1000_DEV_ID_82541ER_LOM:
		hw->mac_type = em_82541;
		break;
	case E1000_DEV_ID_82541ER:
	case E1000_DEV_ID_82541GI:
	case E1000_DEV_ID_82541GI_LF:
	case E1000_DEV_ID_82541GI_MOBILE:
		hw->mac_type = em_82541_rev_2;
		break;
	case E1000_DEV_ID_82547EI:
	case E1000_DEV_ID_82547EI_MOBILE:
		hw->mac_type = em_82547;
		break;
	case E1000_DEV_ID_82547GI:
		hw->mac_type = em_82547_rev_2;
		break;
	case E1000_DEV_ID_82571EB_AF:
	case E1000_DEV_ID_82571EB_AT:
	case E1000_DEV_ID_82571EB_COPPER:
	case E1000_DEV_ID_82571EB_FIBER:
	case E1000_DEV_ID_82571EB_SERDES:
	case E1000_DEV_ID_82571EB_QUAD_COPPER:
	case E1000_DEV_ID_82571EB_QUAD_FIBER:
	case E1000_DEV_ID_82571EB_QUAD_COPPER_LP:
	case E1000_DEV_ID_82571EB_SERDES_DUAL:
	case E1000_DEV_ID_82571EB_SERDES_QUAD:
	case E1000_DEV_ID_82571PT_QUAD_COPPER:
		hw->mac_type = em_82571;
		break;
	case E1000_DEV_ID_82572EI_COPPER:
	case E1000_DEV_ID_82572EI_FIBER:
	case E1000_DEV_ID_82572EI_SERDES:
	case E1000_DEV_ID_82572EI:
		hw->mac_type = em_82572;
		break;
	case E1000_DEV_ID_82573E:
	case E1000_DEV_ID_82573E_IAMT:
	case E1000_DEV_ID_82573E_PM:
	case E1000_DEV_ID_82573L:
	case E1000_DEV_ID_82573L_PL_1:
	case E1000_DEV_ID_82573L_PL_2:
	case E1000_DEV_ID_82573V_PM:
		hw->mac_type = em_82573;
		break;
	case E1000_DEV_ID_82574L:
	case E1000_DEV_ID_82574LA:
	case E1000_DEV_ID_82583V:
		hw->mac_type = em_82574;
		break;
	case E1000_DEV_ID_82575EB_PT:
	case E1000_DEV_ID_82575EB_PF:
	case E1000_DEV_ID_82575GB_QP:
	case E1000_DEV_ID_82575GB_QP_PM:
		hw->mac_type = em_82575;
		hw->initialize_hw_bits_disable = 1;
		break;
	case E1000_DEV_ID_82576:
	case E1000_DEV_ID_82576_FIBER:
	case E1000_DEV_ID_82576_SERDES:
	case E1000_DEV_ID_82576_QUAD_COPPER:
	case E1000_DEV_ID_82576_QUAD_CU_ET2:
	case E1000_DEV_ID_82576_NS:
	case E1000_DEV_ID_82576_NS_SERDES:
	case E1000_DEV_ID_82576_SERDES_QUAD:
		hw->mac_type = em_82576;
		hw->initialize_hw_bits_disable = 1;
		break;
	case E1000_DEV_ID_82580_COPPER:
	case E1000_DEV_ID_82580_FIBER:
	case E1000_DEV_ID_82580_QUAD_FIBER:
	case E1000_DEV_ID_82580_SERDES:
	case E1000_DEV_ID_82580_SGMII:
	case E1000_DEV_ID_82580_COPPER_DUAL:
	case E1000_DEV_ID_DH89XXCC_SGMII:
	case E1000_DEV_ID_DH89XXCC_SERDES:
	case E1000_DEV_ID_DH89XXCC_BACKPLANE:
	case E1000_DEV_ID_DH89XXCC_SFP:
		hw->mac_type = em_82580;
		hw->initialize_hw_bits_disable = 1;
		break;
	case E1000_DEV_ID_I210_COPPER:
	case E1000_DEV_ID_I210_COPPER_OEM1:
	case E1000_DEV_ID_I210_COPPER_IT:
	case E1000_DEV_ID_I210_FIBER:
	case E1000_DEV_ID_I210_SERDES:
	case E1000_DEV_ID_I210_SGMII:
	case E1000_DEV_ID_I210_COPPER_FLASHLESS:
	case E1000_DEV_ID_I210_SERDES_FLASHLESS:
	case E1000_DEV_ID_I211_COPPER:
		hw->mac_type = em_i210;
		hw->initialize_hw_bits_disable = 1;
		hw->eee_enable = 1;
		break;
	case E1000_DEV_ID_I350_COPPER:
	case E1000_DEV_ID_I350_FIBER:
	case E1000_DEV_ID_I350_SERDES:
	case E1000_DEV_ID_I350_SGMII:
	case E1000_DEV_ID_I350_DA4:
	case E1000_DEV_ID_I354_BACKPLANE_1GBPS:
	case E1000_DEV_ID_I354_SGMII:
	case E1000_DEV_ID_I354_BACKPLANE_2_5GBPS:
		hw->mac_type = em_i350;
		hw->initialize_hw_bits_disable = 1;
		hw->eee_enable = 1;
		break;
	case E1000_DEV_ID_80003ES2LAN_COPPER_SPT:
	case E1000_DEV_ID_80003ES2LAN_SERDES_SPT:
	case E1000_DEV_ID_80003ES2LAN_COPPER_DPT:
	case E1000_DEV_ID_80003ES2LAN_SERDES_DPT:
		hw->mac_type = em_80003es2lan;
		break;
	case E1000_DEV_ID_ICH8_IFE:
	case E1000_DEV_ID_ICH8_IFE_G:
	case E1000_DEV_ID_ICH8_IFE_GT:
	case E1000_DEV_ID_ICH8_IGP_AMT:
	case E1000_DEV_ID_ICH8_IGP_C:
	case E1000_DEV_ID_ICH8_IGP_M:
	case E1000_DEV_ID_ICH8_IGP_M_AMT:
	case E1000_DEV_ID_ICH8_82567V_3:
		hw->mac_type = em_ich8lan;
		break;
	case E1000_DEV_ID_ICH9_BM:
	case E1000_DEV_ID_ICH9_IFE:
	case E1000_DEV_ID_ICH9_IFE_G:
	case E1000_DEV_ID_ICH9_IFE_GT:
	case E1000_DEV_ID_ICH9_IGP_AMT:
	case E1000_DEV_ID_ICH9_IGP_C:
	case E1000_DEV_ID_ICH9_IGP_M:
	case E1000_DEV_ID_ICH9_IGP_M_AMT:
	case E1000_DEV_ID_ICH9_IGP_M_V:
	case E1000_DEV_ID_ICH10_R_BM_LF:
	case E1000_DEV_ID_ICH10_R_BM_LM:
	case E1000_DEV_ID_ICH10_R_BM_V:
		hw->mac_type = em_ich9lan;
		break;
	case E1000_DEV_ID_ICH10_D_BM_LF:
	case E1000_DEV_ID_ICH10_D_BM_LM:
	case E1000_DEV_ID_ICH10_D_BM_V:
		hw->mac_type = em_ich10lan;
		break;
	case E1000_DEV_ID_PCH_M_HV_LC:
	case E1000_DEV_ID_PCH_M_HV_LM:
	case E1000_DEV_ID_PCH_D_HV_DC:
	case E1000_DEV_ID_PCH_D_HV_DM:
		hw->mac_type = em_pchlan;
		hw->eee_enable = 1;
		break;
	case E1000_DEV_ID_PCH2_LV_LM:
	case E1000_DEV_ID_PCH2_LV_V:
		hw->mac_type = em_pch2lan;
		break;
	case E1000_DEV_ID_PCH_LPT_I217_LM:
	case E1000_DEV_ID_PCH_LPT_I217_V:
	case E1000_DEV_ID_PCH_LPTLP_I218_LM:
	case E1000_DEV_ID_PCH_LPTLP_I218_V:
	case E1000_DEV_ID_PCH_I218_LM2:
	case E1000_DEV_ID_PCH_I218_V2:
	case E1000_DEV_ID_PCH_I218_LM3:
	case E1000_DEV_ID_PCH_I218_V3:
		hw->mac_type = em_pch_lpt;
		break;
	case E1000_DEV_ID_PCH_SPT_I219_LM:
	case E1000_DEV_ID_PCH_SPT_I219_V:
	case E1000_DEV_ID_PCH_SPT_I219_LM2:
	case E1000_DEV_ID_PCH_SPT_I219_V2:
	case E1000_DEV_ID_PCH_LBG_I219_LM3:
	case E1000_DEV_ID_PCH_SPT_I219_LM4:
	case E1000_DEV_ID_PCH_SPT_I219_V4:
	case E1000_DEV_ID_PCH_SPT_I219_LM5:
	case E1000_DEV_ID_PCH_SPT_I219_V5:
	case E1000_DEV_ID_PCH_CMP_I219_LM12:
	case E1000_DEV_ID_PCH_CMP_I219_V12:
		hw->mac_type = em_pch_spt;
		break;
	case E1000_DEV_ID_PCH_CNP_I219_LM6:
	case E1000_DEV_ID_PCH_CNP_I219_V6:
	case E1000_DEV_ID_PCH_CNP_I219_LM7:
	case E1000_DEV_ID_PCH_CNP_I219_V7:
	case E1000_DEV_ID_PCH_ICP_I219_LM8:
	case E1000_DEV_ID_PCH_ICP_I219_V8:
	case E1000_DEV_ID_PCH_ICP_I219_LM9:
	case E1000_DEV_ID_PCH_ICP_I219_V9:
	case E1000_DEV_ID_PCH_CMP_I219_LM10:
	case E1000_DEV_ID_PCH_CMP_I219_V10:
	case E1000_DEV_ID_PCH_CMP_I219_LM11:
	case E1000_DEV_ID_PCH_CMP_I219_V11:
		hw->mac_type = em_pch_cnp;
		break;
	case E1000_DEV_ID_PCH_TGP_I219_LM13:
	case E1000_DEV_ID_PCH_TGP_I219_V13:
	case E1000_DEV_ID_PCH_TGP_I219_LM14:
	case E1000_DEV_ID_PCH_TGP_I219_V14:
	case E1000_DEV_ID_PCH_TGP_I219_LM15:
	case E1000_DEV_ID_PCH_TGP_I219_V15:
		hw->mac_type = em_pch_tgp;
		break;
	case E1000_DEV_ID_PCH_ADP_I219_LM16:
	case E1000_DEV_ID_PCH_ADP_I219_V16:
	case E1000_DEV_ID_PCH_ADP_I219_LM17:
	case E1000_DEV_ID_PCH_ADP_I219_V17:
	case E1000_DEV_ID_PCH_RPL_I219_LM22:
	case E1000_DEV_ID_PCH_RPL_I219_V22:
	case E1000_DEV_ID_PCH_RPL_I219_LM23:
	case E1000_DEV_ID_PCH_RPL_I219_V23:
		hw->mac_type = em_pch_adp;
		break;
	case E1000_DEV_ID_PCH_MTP_I219_LM18:
	case E1000_DEV_ID_PCH_MTP_I219_V18:
	case E1000_DEV_ID_PCH_MTP_I219_LM19:
	case E1000_DEV_ID_PCH_MTP_I219_V19:
	case E1000_DEV_ID_PCH_LNP_I219_LM20:
	case E1000_DEV_ID_PCH_LNP_I219_V20:
	case E1000_DEV_ID_PCH_LNP_I219_LM21:
	case E1000_DEV_ID_PCH_LNP_I219_V21:
	case E1000_DEV_ID_PCH_ARL_I219_LM24:
	case E1000_DEV_ID_PCH_ARL_I219_V24:
		hw->mac_type = em_pch_mtp;
		break;
	case E1000_DEV_ID_PCH_PTP_I219_LM25:
	case E1000_DEV_ID_PCH_PTP_I219_V25:
	case E1000_DEV_ID_PCH_WCL_I219_LM27:
	case E1000_DEV_ID_PCH_WCL_I219_V27:
		hw->mac_type = em_pch_ptp;
		break;
	case E1000_DEV_ID_EP80579_LAN_1:
		hw->mac_type = em_icp_xxxx;
		hw->icp_xxxx_port_num = 0;
		break;
	case E1000_DEV_ID_EP80579_LAN_2:
	case E1000_DEV_ID_EP80579_LAN_4:
		hw->mac_type = em_icp_xxxx;
		hw->icp_xxxx_port_num = 1;
		break;
	case E1000_DEV_ID_EP80579_LAN_3:
	case E1000_DEV_ID_EP80579_LAN_5:
		hw->mac_type = em_icp_xxxx;
		hw->icp_xxxx_port_num = 2;
		break;
	case E1000_DEV_ID_EP80579_LAN_6:
		hw->mac_type = em_icp_xxxx;
		hw->icp_xxxx_port_num = 3;
		break;
	default:
		/* Should never have loaded on this device */
		return -E1000_ERR_MAC_TYPE;
	}

	switch (hw->mac_type) {
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
	case em_pch_lpt:
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		hw->swfwhw_semaphore_present = TRUE;
		hw->asf_firmware_present = TRUE;
		break;
	case em_80003es2lan:
	case em_82575:
	case em_82576:
	case em_82580:
	case em_i210:
	case em_i350:
		hw->swfw_sync_present = TRUE;
		/* FALLTHROUGH */
	case em_82571:
	case em_82572:
	case em_82573:
	case em_82574:
		hw->eeprom_semaphore_present = TRUE;
		/* FALLTHROUGH */
	case em_82541:
	case em_82547:
	case em_82541_rev_2:
	case em_82547_rev_2:
		hw->asf_firmware_present = TRUE;
		break;
	default:
		break;
	}

	return E1000_SUCCESS;
}

static int32_t em_set_sfp_media_type_82575(struct em_hw *hw)
{
	struct sfp_e1000_flags eth_flags;
	int32_t ret_val = E1000_ERR_CONFIG;
	uint32_t ctrl_ext = 0;
	uint8_t transceiver_type = 0;
	int32_t timeout = 3;

	/* Turn I2C interface ON and power on sfp cage */
	ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
	ctrl_ext &= ~E1000_CTRL_EXT_SDP3_DATA;
	E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext | E1000_CTRL_I2C_ENA);

	E1000_WRITE_FLUSH(hw);

	/* Read SFP module data */
	while (timeout) {
		ret_val = em_read_sfp_data_byte(hw,
			E1000_I2CCMD_SFP_DATA_ADDR(E1000_SFF_IDENTIFIER_OFFSET),
			&transceiver_type);
		if (ret_val == E1000_SUCCESS)
			break;
		msec_delay(100);
		timeout--;
	}
	if (ret_val != E1000_SUCCESS)
		goto out;

	ret_val = em_read_sfp_data_byte(hw,
			E1000_I2CCMD_SFP_DATA_ADDR(E1000_SFF_ETH_FLAGS_OFFSET),
			(uint8_t *)&eth_flags);
	if (ret_val != E1000_SUCCESS)
		goto out;

	/* Check if there is some SFP module plugged and powered */
	if ((transceiver_type == E1000_SFF_IDENTIFIER_SFP) ||
	    (transceiver_type == E1000_SFF_IDENTIFIER_SFF)) {
		if (eth_flags.e1000_base_lx || eth_flags.e1000_base_sx) {
			hw->media_type = em_media_type_internal_serdes;
		} else if (eth_flags.e100_base_fx || eth_flags.e100_base_lx) {
			hw->media_type = em_media_type_internal_serdes;
			hw->sgmii_active = TRUE;
		} else if (eth_flags.e1000_base_t) {
			hw->media_type = em_media_type_copper;
			hw->sgmii_active = TRUE;
		} else {
			DEBUGOUT("PHY module has not been recognized\n");
			ret_val = E1000_ERR_CONFIG;
			goto out;
		}
	} else {
		ret_val = E1000_ERR_CONFIG;
		goto out;
	}
	ret_val = E1000_SUCCESS;
out:
	/* Restore I2C interface setting */
	E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
	return ret_val;
}

static void
em_set_media_type(struct em_hw *hw)
{
	uint32_t status, ctrl_ext, mdic;
	DEBUGFUNC("em_set_media_type");

	if (hw->mac_type != em_82543) {
		/* tbi_compatibility is only valid on 82543 */
		hw->tbi_compatibility_en = FALSE;
	}

	if (hw->mac_type == em_82575 || hw->mac_type == em_82580 ||
	    hw->mac_type == em_82576 ||
	    hw->mac_type == em_i210 || hw->mac_type == em_i350) {
		hw->media_type = em_media_type_copper;
		hw->sgmii_active = FALSE;

		ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
		switch (ctrl_ext & E1000_CTRL_EXT_LINK_MODE_MASK) {
		case E1000_CTRL_EXT_LINK_MODE_1000BASE_KX:
			hw->media_type = em_media_type_internal_serdes;
			ctrl_ext |= E1000_CTRL_I2C_ENA;
			break;
		case E1000_CTRL_EXT_LINK_MODE_SGMII:
			mdic = EM_READ_REG(hw, E1000_MDICNFG);
			ctrl_ext |= E1000_CTRL_I2C_ENA;
			if (mdic & E1000_MDICNFG_EXT_MDIO) {
				hw->media_type = em_media_type_copper;
				hw->sgmii_active = TRUE;
				break;
			}
			/* FALLTHROUGH */
		case E1000_CTRL_EXT_LINK_MODE_PCIE_SERDES:
			ctrl_ext |= E1000_CTRL_I2C_ENA;
			if (em_set_sfp_media_type_82575(hw) != 0) {
				hw->media_type = em_media_type_internal_serdes;
				if ((ctrl_ext & E1000_CTRL_EXT_LINK_MODE_MASK) ==
				    E1000_CTRL_EXT_LINK_MODE_SGMII) {
					hw->media_type = em_media_type_copper;
					hw->sgmii_active = TRUE;
				}
			}

			ctrl_ext &= ~E1000_CTRL_EXT_LINK_MODE_MASK;
			if (hw->sgmii_active)
				ctrl_ext |= E1000_CTRL_EXT_LINK_MODE_SGMII;
			else
				ctrl_ext |= E1000_CTRL_EXT_LINK_MODE_PCIE_SERDES;
			break;
		default:
			ctrl_ext &= ~E1000_CTRL_I2C_ENA;
			break;
		}
		E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
		return;
	}

	switch (hw->device_id) {
	case E1000_DEV_ID_82545GM_SERDES:
	case E1000_DEV_ID_82546GB_SERDES:
	case E1000_DEV_ID_82571EB_SERDES:
	case E1000_DEV_ID_82571EB_SERDES_DUAL:
	case E1000_DEV_ID_82571EB_SERDES_QUAD:
	case E1000_DEV_ID_82572EI_SERDES:
	case E1000_DEV_ID_80003ES2LAN_SERDES_DPT:
		hw->media_type = em_media_type_internal_serdes;
		break;
	case E1000_DEV_ID_EP80579_LAN_1:
	case E1000_DEV_ID_EP80579_LAN_2:
	case E1000_DEV_ID_EP80579_LAN_3:
	case E1000_DEV_ID_EP80579_LAN_4:
	case E1000_DEV_ID_EP80579_LAN_5:
	case E1000_DEV_ID_EP80579_LAN_6:
		hw->media_type = em_media_type_copper;
		break;
	default:
		switch (hw->mac_type) {
		case em_82542_rev2_0:
		case em_82542_rev2_1:
			hw->media_type = em_media_type_fiber;
			break;
		case em_ich8lan:
		case em_ich9lan:
		case em_ich10lan:
		case em_pchlan:
		case em_pch2lan:
		case em_pch_lpt:
		case em_pch_spt:
		case em_pch_cnp:
		case em_pch_tgp:
		case em_pch_adp:
		case em_pch_mtp:
		case em_pch_ptp:
		case em_82573:
		case em_82574:
			/*
			 * The STATUS_TBIMODE bit is reserved or reused for
			 * the this device.
			 */
			hw->media_type = em_media_type_copper;
			break;
		default:
			status = E1000_READ_REG(hw, STATUS);
			if (status & E1000_STATUS_TBIMODE) {
				hw->media_type = em_media_type_fiber;
				/* tbi_compatibility not valid on fiber */
				hw->tbi_compatibility_en = FALSE;
			} else {
				hw->media_type = em_media_type_copper;
			}
			break;
		}
	}
}

static int32_t
em_reset_hw(struct em_hw *hw)
{
	uint32_t ctrl;
	uint32_t ctrl_ext;
	uint32_t icr;
	uint32_t manc;
	uint32_t led_ctrl;
	uint32_t timeout;
	uint32_t extcnf_ctrl;
	int32_t  ret_val;
	DEBUGFUNC("em_reset_hw");

	/* For 82542 (rev 2.0), disable MWI before issuing a device reset */
	if (hw->mac_type == em_82542_rev2_0) {
		DEBUGOUT("Disabling MWI on 82542 rev 2.0\n");
		em_pci_clear_mwi(hw);
	}
	if (hw->bus_type == em_bus_type_pci_express) {
		/*
		 * Prevent the PCI-E bus from sticking if there is no TLP
		 * connection on the last TLP read/write transaction when MAC
		 * is reset.
		 */
		if (em_disable_pciex_master(hw) != E1000_SUCCESS) {
			DEBUGOUT("PCI-E Master disable polling has failed.\n");
		}
	}

        /* Set the completion timeout for 82575 chips */
        if (hw->mac_type == em_82575 || hw->mac_type == em_82580 ||
	    hw->mac_type == em_82576 ||
	    hw->mac_type == em_i210 || hw->mac_type == em_i350) {
                ret_val = em_set_pciex_completion_timeout(hw);
                if (ret_val) {              
                        DEBUGOUT("PCI-E Set completion timeout has failed.\n");
                }
        }

	/* Clear interrupt mask to stop board from generating interrupts */
	DEBUGOUT("Masking off all interrupts\n");
	E1000_WRITE_REG(hw, IMC, 0xffffffff);
	/*
	 * Disable the Transmit and Receive units.  Then delay to allow any
	 * pending transactions to complete before we hit the MAC with the
	 * global reset.
	 */
	E1000_WRITE_REG(hw, RCTL, 0);
	E1000_WRITE_REG(hw, TCTL, E1000_TCTL_PSP);
	E1000_WRITE_FLUSH(hw);
	/*
	 * The tbi_compatibility_on Flag must be cleared when Rctl is
	 * cleared.
	 */
	hw->tbi_compatibility_on = FALSE;
	/*
	 * Delay to allow any outstanding PCI transactions to complete before
	 * resetting the device
	 */
	msec_delay(10);

	ctrl = E1000_READ_REG(hw, CTRL);

	/* Must reset the PHY before resetting the MAC */
	if ((hw->mac_type == em_82541) || (hw->mac_type == em_82547)) {
		E1000_WRITE_REG(hw, CTRL, (ctrl | E1000_CTRL_PHY_RST));
		msec_delay(5);
	}
	/*
	 * Must acquire the MDIO ownership before MAC reset. Ownership
	 * defaults to firmware after a reset.
	 */
	if ((hw->mac_type == em_82573) || (hw->mac_type == em_82574)) {
		timeout = 10;

		extcnf_ctrl = E1000_READ_REG(hw, EXTCNF_CTRL);
		extcnf_ctrl |= E1000_EXTCNF_CTRL_MDIO_SW_OWNERSHIP;

		do {
			E1000_WRITE_REG(hw, EXTCNF_CTRL, extcnf_ctrl);
			extcnf_ctrl = E1000_READ_REG(hw, EXTCNF_CTRL);

			if (extcnf_ctrl & E1000_EXTCNF_CTRL_MDIO_SW_OWNERSHIP)
				break;
			else
				extcnf_ctrl |= 
				    E1000_EXTCNF_CTRL_MDIO_SW_OWNERSHIP;

			msec_delay(2);
			timeout--;
		} while (timeout);
	}
	/* Workaround for ICH8 bit corruption issue in FIFO memory */
	if (hw->mac_type == em_ich8lan) {
		/* Set Tx and Rx buffer allocation to 8k apiece. */
		E1000_WRITE_REG(hw, PBA, E1000_PBA_8K);
		/* Set Packet Buffer Size to 16k. */
		E1000_WRITE_REG(hw, PBS, E1000_PBS_16K);
	}
	/*
	 * Issue a global reset to the MAC.  This will reset the chip's
	 * transmit, receive, DMA, and link units.  It will not effect the
	 * current PCI configuration.  The global reset bit is self-
	 * clearing, and should clear within a microsecond.
	 */
	DEBUGOUT("Issuing a global reset to MAC\n");

	switch (hw->mac_type) {
	case em_82544:
	case em_82540:
	case em_82545:
	case em_82546:
	case em_82541:
	case em_82541_rev_2:
		/*
		 * These controllers can't ack the 64-bit write when issuing
		 * the reset, so use IO-mapping as a workaround to issue the
		 * reset
		 */
		E1000_WRITE_REG_IO(hw, CTRL, (ctrl | E1000_CTRL_RST));
		break;
	case em_82545_rev_3:
	case em_82546_rev_3:
		/* Reset is performed on a shadow of the control register */
		E1000_WRITE_REG(hw, CTRL_DUP, (ctrl | E1000_CTRL_RST));
		break;
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
	case em_pch_lpt:
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		if (!hw->phy_reset_disable &&
		    em_check_phy_reset_block(hw) == E1000_SUCCESS) {
			/*
			 * PHY HW reset requires MAC CORE reset at the same
			 * time to make sure the interface between MAC and
			 * the external PHY is reset.
			 */
			ctrl |= E1000_CTRL_PHY_RST;
			/*
			 * Gate automatic PHY configuration by hardware on
			 * non-managed 82579
			 */
			if ((hw->mac_type == em_pch2lan) &&
				!(E1000_READ_REG(hw, FWSM) & E1000_FWSM_FW_VALID)) {
				em_gate_hw_phy_config_ich8lan(hw, TRUE);
			}
		}
		em_get_software_flag(hw);
		E1000_WRITE_REG(hw, CTRL, (ctrl | E1000_CTRL_RST));
		/* HW reset releases software_flag */
		hw->sw_flag = 0;
		msec_delay(20);

		/* Ungate automatic PHY configuration on non-managed 82579 */
		if (hw->mac_type == em_pch2lan && !hw->phy_reset_disable &&
		    !(E1000_READ_REG(hw, FWSM) & E1000_FWSM_FW_VALID)) {
			msec_delay(10);
			em_gate_hw_phy_config_ich8lan(hw, FALSE);
		}
 		break;
	default:
		E1000_WRITE_REG(hw, CTRL, (ctrl | E1000_CTRL_RST));
		break;
	}

	if (em_check_phy_reset_block(hw) == E1000_SUCCESS) {
		if (hw->mac_type == em_pchlan) {
			ret_val = em_hv_phy_workarounds_ich8lan(hw);
			if (ret_val)
				return ret_val;
		}
		else if (hw->mac_type == em_pch2lan) {
			ret_val = em_lv_phy_workarounds_ich8lan(hw);
			if (ret_val)
				return ret_val;
		}
	}

	/*
	 * After MAC reset, force reload of EEPROM to restore power-on
	 * settings to device.  Later controllers reload the EEPROM
	 * automatically, so just wait for reload to complete.
	 */
	switch (hw->mac_type) {
	case em_82542_rev2_0:
	case em_82542_rev2_1:
	case em_82543:
	case em_82544:
		/* Wait for reset to complete */
		usec_delay(10);
		ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
		ctrl_ext |= E1000_CTRL_EXT_EE_RST;
		E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
		E1000_WRITE_FLUSH(hw);
		/* Wait for EEPROM reload */
		msec_delay(2);
		break;
	case em_82541:
	case em_82541_rev_2:
	case em_82547:
	case em_82547_rev_2:
		/* Wait for EEPROM reload */
		msec_delay(20);
		break;
	case em_82573:
	case em_82574:
		if (em_is_onboard_nvm_eeprom(hw) == FALSE) {
			usec_delay(10);
			ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
			ctrl_ext |= E1000_CTRL_EXT_EE_RST;
			E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
			E1000_WRITE_FLUSH(hw);
		}
		/* FALLTHROUGH */

		/* Auto read done will delay 5ms or poll based on mac type */
		ret_val = em_get_auto_rd_done(hw);
		if (ret_val)
			return ret_val;
		break;
	default:
		/* Wait for EEPROM reload (it happens automatically) */
		msec_delay(5);
		break;
	}

	/* Disable HW ARPs on ASF enabled adapters */
	if (hw->mac_type >= em_82540 && hw->mac_type <= em_82547_rev_2 &&
	    hw->mac_type != em_icp_xxxx) {
		manc = E1000_READ_REG(hw, MANC);
		manc &= ~(E1000_MANC_ARP_EN);
		E1000_WRITE_REG(hw, MANC, manc);
	}
	if ((hw->mac_type == em_82541) || (hw->mac_type == em_82547)) {
		em_phy_init_script(hw);

		/* Configure activity LED after PHY reset */
		led_ctrl = E1000_READ_REG(hw, LEDCTL);
		led_ctrl &= IGP_ACTIVITY_LED_MASK;
		led_ctrl |= (IGP_ACTIVITY_LED_ENABLE | IGP_LED3_MODE);
		E1000_WRITE_REG(hw, LEDCTL, led_ctrl);
	}

	/*
	 * For PCH, this write will make sure that any noise
	 * will be detected as a CRC error and be dropped rather than show up
	 * as a bad packet to the DMA engine.
	 */
	if (hw->mac_type == em_pchlan)
		E1000_WRITE_REG(hw, CRC_OFFSET, 0x65656565);
	
	/* Clear interrupt mask to stop board from generating interrupts */
	DEBUGOUT("Masking off all interrupts\n");
	E1000_WRITE_REG(hw, IMC, 0xffffffff);

	/* Clear any pending interrupt events. */
	icr = E1000_READ_REG(hw, ICR);

	/* If MWI was previously enabled, reenable it. */
	if (hw->mac_type == em_82542_rev2_0) {
		if (hw->pci_cmd_word & CMD_MEM_WRT_INVALIDATE)
			em_pci_set_mwi(hw);
	}
	if (IS_ICH8(hw->mac_type)) {
		uint32_t reg = E1000_READ_REG(hw, KABGTXD);
		reg |= E1000_KABGTXD_BGSQLBIAS;
		E1000_WRITE_REG(hw, KABGTXD, reg);

		if (hw->mac_type >= em_pch_ptp) {
			reg = E1000_READ_REG(hw, CTRL_EXT);
			reg &= ~E1000_CTRL_EXT_DPG_EN;
			E1000_WRITE_REG(hw, CTRL_EXT, reg);
		}
	}

	if (hw->mac_type == em_82580 || hw->mac_type == em_i350) {
		uint32_t mdicnfg;
		uint16_t nvm_data;

		/* clear global device reset status bit */
		EM_WRITE_REG(hw, E1000_STATUS, E1000_STATUS_DEV_RST_SET);

		em_read_eeprom(hw, EEPROM_INIT_CONTROL3_PORT_A +
		    NVM_82580_LAN_FUNC_OFFSET(hw->bus_func), 1,
		    &nvm_data);

		mdicnfg = EM_READ_REG(hw, E1000_MDICNFG);
		if (nvm_data & NVM_WORD24_EXT_MDIO)
			mdicnfg |= E1000_MDICNFG_EXT_MDIO;
		if (nvm_data & NVM_WORD24_COM_MDIO)
			mdicnfg |= E1000_MDICNFG_COM_MDIO;
		EM_WRITE_REG(hw, E1000_MDICNFG, mdicnfg);
	}

	if (hw->mac_type == em_i210 || hw->mac_type == em_i350)
		em_set_eee_i350(hw);

	return E1000_SUCCESS;
}

static void
em_initialize_hardware_bits(struct em_softc *sc)
{
	struct em_hw *hw = &sc->hw;
	struct em_queue *que;

	DEBUGFUNC("em_initialize_hardware_bits");

	if ((hw->mac_type >= em_82571) && (!hw->initialize_hw_bits_disable)) {
		/* Settings common to all silicon */
		uint32_t reg_ctrl, reg_ctrl_ext;
		uint32_t reg_tarc0, reg_tarc1;
		uint32_t reg_tctl;
		uint32_t reg_txdctl;
		reg_tarc0 = E1000_READ_REG(hw, TARC0);
		reg_tarc0 &= ~0x78000000;	/* Clear bits 30, 29, 28, and
						 * 27 */
		FOREACH_QUEUE(sc, que) {
			reg_txdctl = E1000_READ_REG(hw, TXDCTL(que->me));
			reg_txdctl |= E1000_TXDCTL_COUNT_DESC;	/* Set bit 22 */
			E1000_WRITE_REG(hw, TXDCTL(que->me), reg_txdctl);
		}

		/*
		 * Old code always initialized queue 1,
		 * even when unused, keep behaviour
		 */
		if (sc->num_queues == 1) {
			reg_txdctl = E1000_READ_REG(hw, TXDCTL(1));
			reg_txdctl |= E1000_TXDCTL_COUNT_DESC;
			E1000_WRITE_REG(hw, TXDCTL(1), reg_txdctl);
		}

		switch (hw->mac_type) {
		case em_82571:
		case em_82572:
			reg_tarc1 = E1000_READ_REG(hw, TARC1);
			reg_tctl = E1000_READ_REG(hw, TCTL);

			/* Set the phy Tx compatible mode bits */
			reg_tarc1 &= ~0x60000000; /* Clear bits 30 and 29 */

			reg_tarc0 |= 0x07800000; /* Set TARC0 bits 23-26 */
			reg_tarc1 |= 0x07000000; /* Set TARC1 bits 24-26 */

			if (reg_tctl & E1000_TCTL_MULR)
				/* Clear bit 28 if MULR is 1b */ 
				reg_tarc1 &= ~0x10000000;
			else
				/* Set bit 28 if MULR is 0b */
				reg_tarc1 |= 0x10000000;

			E1000_WRITE_REG(hw, TARC1, reg_tarc1);
			break;
		case em_82573:
		case em_82574:
			reg_ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
			reg_ctrl = E1000_READ_REG(hw, CTRL);

			reg_ctrl_ext &= ~0x00800000;	/* Clear bit 23 */
			reg_ctrl_ext |= 0x00400000;	/* Set bit 22 */
			reg_ctrl &= ~0x20000000;	/* Clear bit 29 */

			E1000_WRITE_REG(hw, CTRL_EXT, reg_ctrl_ext);
			E1000_WRITE_REG(hw, CTRL, reg_ctrl);
			break;
		case em_80003es2lan:
			if ((hw->media_type == em_media_type_fiber) ||
			(hw->media_type == em_media_type_internal_serdes)) {
				/* Clear bit 20 */
				reg_tarc0 &= ~0x00100000;
			}
			reg_tctl = E1000_READ_REG(hw, TCTL);
			reg_tarc1 = E1000_READ_REG(hw, TARC1);
			if (reg_tctl & E1000_TCTL_MULR)
				/* Clear bit 28 if MULR is 1b */
				reg_tarc1 &= ~0x10000000;
			else
				/* Set bit 28 if MULR is 0b */
				reg_tarc1 |= 0x10000000;

			E1000_WRITE_REG(hw, TARC1, reg_tarc1);
			break;
		case em_ich8lan:
		case em_ich9lan:
		case em_ich10lan:
		case em_pchlan:
		case em_pch2lan:
		case em_pch_lpt:
		case em_pch_spt:
		case em_pch_cnp:
		case em_pch_tgp:
		case em_pch_adp:
		case em_pch_mtp:
		case em_pch_ptp:
			if (hw->mac_type == em_ich8lan)
				/* Set TARC0 bits 29 and 28 */
				reg_tarc0 |= 0x30000000;

			reg_ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
			reg_ctrl_ext |= 0x00400000;	/* Set bit 22 */
			/* Enable PHY low-power state when MAC is at D3 w/o WoL */
			if (hw->mac_type >= em_pchlan)
				reg_ctrl_ext |= E1000_CTRL_EXT_PHYPDEN;
			E1000_WRITE_REG(hw, CTRL_EXT, reg_ctrl_ext);

			reg_tarc0 |= 0x0d800000;	/* Set TARC0 bits 23,
							 * 24, 26, 27 */

			reg_tarc1 = E1000_READ_REG(hw, TARC1);
			reg_tctl = E1000_READ_REG(hw, TCTL);

			if (reg_tctl & E1000_TCTL_MULR)
				/* Clear bit 28 if MULR is 1b */
				reg_tarc1 &= ~0x10000000;
			else
				/* Set bit 28 if MULR is 0b */
				reg_tarc1 |= 0x10000000;

			reg_tarc1 |= 0x45000000;	/* Set bit 24, 26 and 
							 * 30 */

			E1000_WRITE_REG(hw, TARC1, reg_tarc1);
			break;
		default:
			break;
		}

		E1000_WRITE_REG(hw, TARC0, reg_tarc0);
	}
}

static void
em_toggle_lanphypc_pch_lpt(struct em_hw *hw)
{
	uint32_t mac_reg;

	DEBUGFUNC("e1000_toggle_lanphypc_pch_lpt");

	/* Set Phy Config Counter to 50msec */
	mac_reg = E1000_READ_REG(hw, FEXTNVM3);
	mac_reg &= ~E1000_FEXTNVM3_PHY_CFG_COUNTER_MASK;
	mac_reg |= E1000_FEXTNVM3_PHY_CFG_COUNTER_50MSEC;
	E1000_WRITE_REG(hw, FEXTNVM3, mac_reg);

	/* Toggle LANPHYPC Value bit */
	mac_reg = E1000_READ_REG(hw, CTRL);
	mac_reg |= E1000_CTRL_LANPHYPC_OVERRIDE;
	mac_reg &= ~E1000_CTRL_LANPHYPC_VALUE;
	E1000_WRITE_REG(hw, CTRL, mac_reg);
	E1000_WRITE_FLUSH(hw);
	msec_delay(1);
	mac_reg &= ~E1000_CTRL_LANPHYPC_OVERRIDE;
	E1000_WRITE_REG(hw, CTRL, mac_reg);
	E1000_WRITE_FLUSH(hw);

	if (hw->mac_type < em_pch_lpt) {
		msec_delay(50);
	} else {
		uint16_t count = 20;

		do {
			msec_delay(5);
		} while (!(E1000_READ_REG(hw, CTRL_EXT) &
		    E1000_CTRL_EXT_LPCD) && count--);

		msec_delay(30);
	}
}

static int
em_disable_ulp_lpt_lp(struct em_hw *hw, bool force)
{
	int ret_val = E1000_SUCCESS;
	uint32_t mac_reg;
	uint16_t phy_reg;
	int i = 0;

	if ((hw->mac_type < em_pch_lpt) ||
	    (hw->device_id == E1000_DEV_ID_PCH_LPT_I217_LM) ||
	    (hw->device_id == E1000_DEV_ID_PCH_LPT_I217_V) ||
	    (hw->device_id == E1000_DEV_ID_PCH_I218_LM2) ||
	    (hw->device_id == E1000_DEV_ID_PCH_I218_V2))
		return 0;

	if (E1000_READ_REG(hw, FWSM) & E1000_FWSM_FW_VALID) {
		if (force) {
			/* Request ME un-configure ULP mode in the PHY */
			mac_reg = E1000_READ_REG(hw, H2ME);
			mac_reg &= ~E1000_H2ME_ULP;
			mac_reg |= E1000_H2ME_ENFORCE_SETTINGS;
			E1000_WRITE_REG(hw, H2ME, mac_reg);
		}

		/* Poll up to 300msec for ME to clear ULP_CFG_DONE. */
		while (E1000_READ_REG(hw, FWSM) & E1000_FWSM_ULP_CFG_DONE) {
			if (i++ == 30) {
				ret_val = -E1000_ERR_PHY;
				goto out;
			}

			msec_delay(10);
		}
		DEBUGOUT1("ULP_CONFIG_DONE cleared after %dmsec\n", i * 10);

		if (force) {
			mac_reg = E1000_READ_REG(hw, H2ME);
			mac_reg &= ~E1000_H2ME_ENFORCE_SETTINGS;
			E1000_WRITE_REG(hw, H2ME, mac_reg);
		} else {
			/* Clear H2ME.ULP after ME ULP configuration */
			mac_reg = E1000_READ_REG(hw, H2ME);
			mac_reg &= ~E1000_H2ME_ULP;
			E1000_WRITE_REG(hw, H2ME, mac_reg);
		}

		goto out;
	}

	ret_val = em_get_software_flag(hw);
	if (ret_val)
		goto out;

	if (force)
		/* Toggle LANPHYPC Value bit */
		em_toggle_lanphypc_pch_lpt(hw);

	/* Unforce SMBus mode in PHY */
	ret_val = em_read_phy_reg(hw, CV_SMB_CTRL, &phy_reg);
	if (ret_val) {
		/* The MAC might be in PCIe mode, so temporarily force to
		 * SMBus mode in order to access the PHY.
		 */
		mac_reg = E1000_READ_REG(hw, CTRL_EXT);
		mac_reg |= E1000_CTRL_EXT_FORCE_SMBUS;
		E1000_WRITE_REG(hw, CTRL_EXT, mac_reg);

		msec_delay(50);

		ret_val = em_read_phy_reg(hw, CV_SMB_CTRL, &phy_reg);
		if (ret_val)
			goto release;
	}
	phy_reg &= ~CV_SMB_CTRL_FORCE_SMBUS;
	em_write_phy_reg(hw, CV_SMB_CTRL, phy_reg);

	/* Unforce SMBus mode in MAC */
	mac_reg = E1000_READ_REG(hw, CTRL_EXT);
	mac_reg &= ~E1000_CTRL_EXT_FORCE_SMBUS;
	E1000_WRITE_REG(hw, CTRL_EXT, mac_reg);

	/* When ULP mode was previously entered, K1 was disabled by the
	 * hardware.  Re-Enable K1 in the PHY when exiting ULP.
	 */
	ret_val = em_read_phy_reg(hw, HV_PM_CTRL, &phy_reg);
	if (ret_val)
		goto release;
	phy_reg |= HV_PM_CTRL_K1_ENABLE;
	em_write_phy_reg(hw, HV_PM_CTRL, phy_reg);

	/* Clear ULP enabled configuration */
	ret_val = em_read_phy_reg(hw, I218_ULP_CONFIG1, &phy_reg);
	if (ret_val)
		goto release;
	phy_reg &= ~(I218_ULP_CONFIG1_IND |
		     I218_ULP_CONFIG1_STICKY_ULP |
		     I218_ULP_CONFIG1_RESET_TO_SMBUS |
		     I218_ULP_CONFIG1_WOL_HOST |
		     I218_ULP_CONFIG1_INBAND_EXIT |
		     I218_ULP_CONFIG1_EN_ULP_LANPHYPC |
		     I218_ULP_CONFIG1_DIS_CLR_STICKY_ON_PERST |
		     I218_ULP_CONFIG1_DISABLE_SMB_PERST);
	em_write_phy_reg(hw, I218_ULP_CONFIG1, phy_reg);

	/* Commit ULP changes by starting auto ULP configuration */
	phy_reg |= I218_ULP_CONFIG1_START;
	em_write_phy_reg(hw, I218_ULP_CONFIG1, phy_reg);

	/* Clear Disable SMBus Release on PERST# in MAC */
	mac_reg = E1000_READ_REG(hw, FEXTNVM7);
	mac_reg &= ~E1000_FEXTNVM7_DISABLE_SMB_PERST;
	E1000_WRITE_REG(hw, FEXTNVM7, mac_reg);

release:
	em_release_software_flag(hw);
	if (force) {
		em_phy_reset(hw);
		msec_delay(50);
	}
out:
	if (ret_val)
		DEBUGOUT1("Error in ULP disable flow: %d\n", ret_val);

	return ret_val;
}

static int
em_reconfigure_k1_exit_timeout(struct em_hw *hw)
{
	uint32_t fextnvm12;
	uint16_t phy_timeout;
	int r;

	if (hw->mac_type < em_pch_mtp)
		return E1000_SUCCESS;

	fextnvm12 = E1000_READ_REG(hw, FEXTNVM12);
	fextnvm12 &= ~E1000_FEXTNVM12_PHYPD_CTRL_MASK;
	fextnvm12 |= E1000_FEXTNVM12_PHYPD_CTRL_P1;
	E1000_WRITE_REG(hw, FEXTNVM12, fextnvm12);

	DELAY(1000);

	r = em_read_phy_reg(hw, E1000_PHY_TIMEOUTS_REG, &phy_timeout);
	if (r)
		return r;
	phy_timeout &= ~E1000_PHY_TIMEOUTS_K1_EXIT_TO_MASK;
	phy_timeout |= 0xF00;

	return em_write_phy_reg(hw, E1000_PHY_TIMEOUTS_REG, phy_timeout);
}

static int32_t
em_init_hw(struct em_softc *sc)
{
	struct em_hw *hw = &sc->hw;
	struct em_queue *que;
	uint32_t ctrl;
	uint32_t i;
	int32_t  ret_val;
	uint16_t pcix_cmd_word;
	uint16_t pcix_stat_hi_word;
	uint16_t cmd_mmrbc;
	uint16_t stat_mmrbc;
	uint32_t mta_size;
	uint32_t reg_data;
	uint32_t ctrl_ext;
	uint32_t snoop;
	uint32_t fwsm;
	DEBUGFUNC("em_init_hw");

	/* force full DMA clock frequency for ICH8 */
	if (hw->mac_type == em_ich8lan) {
		reg_data = E1000_READ_REG(hw, STATUS);
		reg_data &= ~0x80000000;
		E1000_WRITE_REG(hw, STATUS, reg_data);
	}

	if (hw->mac_type >= em_pchlan) {
		/*
		 * The MAC-PHY interconnect may still be in SMBus mode
		 * after Sx->S0.  Toggle the LANPHYPC Value bit to force
		 * the interconnect to PCIe mode, but only if there is no
		 * firmware present otherwise firmware will have done it.
		 */
		fwsm = E1000_READ_REG(hw, FWSM);
		if ((fwsm & E1000_FWSM_FW_VALID) == 0) {
			ctrl = E1000_READ_REG(hw, CTRL);
			ctrl |=  E1000_CTRL_LANPHYPC_OVERRIDE;
			ctrl &= ~E1000_CTRL_LANPHYPC_VALUE;
			E1000_WRITE_REG(hw, CTRL, ctrl);
			usec_delay(10);
			ctrl &= ~E1000_CTRL_LANPHYPC_OVERRIDE;
			E1000_WRITE_REG(hw, CTRL, ctrl);
			msec_delay(50);
		}

		/* Gate automatic PHY configuration on non-managed 82579 */
		if (hw->mac_type == em_pch2lan)
			em_gate_hw_phy_config_ich8lan(hw, TRUE);

		em_disable_ulp_lpt_lp(hw, TRUE);
		/*
		 * Reset the PHY before any access to it.  Doing so,
		 * ensures that the PHY is in a known good state before
		 * we read/write PHY registers.  The generic reset is
		 * sufficient here, because we haven't determined
		 * the PHY type yet.
		 */
		em_phy_reset(hw);

		/* Ungate automatic PHY configuration on non-managed 82579 */
		if (hw->mac_type == em_pch2lan &&
			(fwsm & E1000_FWSM_FW_VALID) == 0)
			em_gate_hw_phy_config_ich8lan(hw, FALSE);

		/* Set MDIO slow mode before any other MDIO access */
		ret_val = em_set_mdio_slow_mode_hv(hw);
		if (ret_val)
			return ret_val;
	}

	/* Initialize Identification LED */
	ret_val = em_id_led_init(hw);
	if (ret_val) {
		DEBUGOUT("Error Initializing Identification LED\n");
		return ret_val;
	}
	/* Set the media type and TBI compatibility */
	em_set_media_type(hw);

	/* Magic delay that improves problems with i219LM on HP Elitebook */
	msec_delay(1);
	/* Must be called after em_set_media_type because media_type is used */
	em_initialize_hardware_bits(sc);

	/* Disabling VLAN filtering. */
	DEBUGOUT("Initializing the IEEE VLAN\n");
	/* VET hardcoded to standard value and VFTA removed in ICH8/ICH9 LAN */
	if (!IS_ICH8(hw->mac_type)) {
		if (hw->mac_type < em_82545_rev_3)
			E1000_WRITE_REG(hw, VET, 0);
		if (hw->mac_type == em_i350)
			em_clear_vfta_i350(hw);
		else
			em_clear_vfta(hw);
	}
	/* For 82542 (rev 2.0), disable MWI and put the receiver into reset */
	if (hw->mac_type == em_82542_rev2_0) {
		DEBUGOUT("Disabling MWI on 82542 rev 2.0\n");
		em_pci_clear_mwi(hw);
		E1000_WRITE_REG(hw, RCTL, E1000_RCTL_RST);
		E1000_WRITE_FLUSH(hw);
		msec_delay(5);
	}
	/*
	 * Setup the receive address. This involves initializing all of the
	 * Receive Address Registers (RARs 0 - 15).
	 */
	em_init_rx_addrs(hw);

	/* For 82542 (rev 2.0), take the receiver out of reset and enable MWI*/
	if (hw->mac_type == em_82542_rev2_0) {
		E1000_WRITE_REG(hw, RCTL, 0);
		E1000_WRITE_FLUSH(hw);
		msec_delay(1);
		if (hw->pci_cmd_word & CMD_MEM_WRT_INVALIDATE)
			em_pci_set_mwi(hw);
	}
	/* Zero out the Multicast HASH table */
	DEBUGOUT("Zeroing the MTA\n");
	mta_size = E1000_MC_TBL_SIZE;
	if (IS_ICH8(hw->mac_type))
		mta_size = E1000_MC_TBL_SIZE_ICH8LAN;
	for (i = 0; i < mta_size; i++) {
		E1000_WRITE_REG_ARRAY(hw, MTA, i, 0);
		/*
		 * use write flush to prevent Memory Write Block (MWB) from
		 * occurring when accessing our register space
		 */
		E1000_WRITE_FLUSH(hw);
	}
	/*
	 * Set the PCI priority bit correctly in the CTRL register.  This
	 * determines if the adapter gives priority to receives, or if it
	 * gives equal priority to transmits and receives.  Valid only on
	 * 82542 and 82543 silicon.
	 */
	if (hw->dma_fairness && hw->mac_type <= em_82543) {
		ctrl = E1000_READ_REG(hw, CTRL);
		E1000_WRITE_REG(hw, CTRL, ctrl | E1000_CTRL_PRIOR);
	}
	switch (hw->mac_type) {
	case em_82545_rev_3:
	case em_82546_rev_3:
		break;
	default:
		/*
		 * Workaround for PCI-X problem when BIOS sets MMRBC
		 * incorrectly.
		 */
		if (hw->bus_type == em_bus_type_pcix) {
			em_read_pci_cfg(hw, PCIX_COMMAND_REGISTER, 
			    &pcix_cmd_word);
			em_read_pci_cfg(hw, PCIX_STATUS_REGISTER_HI,
			    &pcix_stat_hi_word);
			cmd_mmrbc = (pcix_cmd_word & PCIX_COMMAND_MMRBC_MASK) 
			    >> PCIX_COMMAND_MMRBC_SHIFT;
			stat_mmrbc = (pcix_stat_hi_word & 
			    PCIX_STATUS_HI_MMRBC_MASK) >> 
			    PCIX_STATUS_HI_MMRBC_SHIFT;

			if (stat_mmrbc == PCIX_STATUS_HI_MMRBC_4K)
				stat_mmrbc = PCIX_STATUS_HI_MMRBC_2K;
			if (cmd_mmrbc > stat_mmrbc) {
				pcix_cmd_word &= ~PCIX_COMMAND_MMRBC_MASK;
				pcix_cmd_word |= stat_mmrbc << 
				    PCIX_COMMAND_MMRBC_SHIFT;
				em_write_pci_cfg(hw, PCIX_COMMAND_REGISTER,
				    &pcix_cmd_word);
			}
		}
		break;
	}

	/* More time needed for PHY to initialize */
	if (IS_ICH8(hw->mac_type))
		msec_delay(15);

        /*
	 * The 82578 Rx buffer will stall if wakeup is enabled in host and
	 * the ME.  Reading the BM_WUC register will clear the host wakeup bit.
	 * Reset the phy after disabling host wakeup to reset the Rx buffer.
	 */
	if (hw->phy_type == em_phy_82578) {
		em_read_phy_reg(hw, PHY_REG(BM_WUC_PAGE, 1),
		    (uint16_t *)&reg_data);
		ret_val = em_phy_reset(hw);
		if (ret_val)
			return ret_val;
	}

	/* Call a subroutine to configure the link and setup flow control. */
	ret_val = em_setup_link(hw);

	/* Set the transmit descriptor write-back policy */
	if (hw->mac_type > em_82544) {
		FOREACH_QUEUE(sc, que) {
			ctrl = E1000_READ_REG(hw, TXDCTL(que->me));
			ctrl = (ctrl & ~E1000_TXDCTL_WTHRESH) |
			    E1000_TXDCTL_FULL_TX_DESC_WB;
			E1000_WRITE_REG(hw, TXDCTL(que->me), ctrl);
		}
	}
	if ((hw->mac_type == em_82573) || (hw->mac_type == em_82574)) {
		em_enable_tx_pkt_filtering(hw);
	}
	switch (hw->mac_type) {
	default:
		break;
	case em_80003es2lan:
		/* Enable retransmit on late collisions */
		reg_data = E1000_READ_REG(hw, TCTL);
		reg_data |= E1000_TCTL_RTLC;
		E1000_WRITE_REG(hw, TCTL, reg_data);

		/* Configure Gigabit Carry Extend Padding */
		reg_data = E1000_READ_REG(hw, TCTL_EXT);
		reg_data &= ~E1000_TCTL_EXT_GCEX_MASK;
		reg_data |= DEFAULT_80003ES2LAN_TCTL_EXT_GCEX;
		E1000_WRITE_REG(hw, TCTL_EXT, reg_data);

		/* Configure Transmit Inter-Packet Gap */
		reg_data = E1000_READ_REG(hw, TIPG);
		reg_data &= ~E1000_TIPG_IPGT_MASK;
		reg_data |= DEFAULT_80003ES2LAN_TIPG_IPGT_1000;
		E1000_WRITE_REG(hw, TIPG, reg_data);

		reg_data = E1000_READ_REG_ARRAY(hw, FFLT, 0x0001);
		reg_data &= ~0x00100000;
		E1000_WRITE_REG_ARRAY(hw, FFLT, 0x0001, reg_data);
		/* FALLTHROUGH */
	case em_82571:
	case em_82572:
	case em_82575:
	case em_82576:
	case em_82580:
	case em_i210:
	case em_i350:
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
	case em_pch_lpt:
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		/*
		 * Old code always initialized queue 1,
		 * even when unused, keep behaviour
		 */
		if (sc->num_queues == 1) {
			ctrl = E1000_READ_REG(hw, TXDCTL(1));
			ctrl = (ctrl & ~E1000_TXDCTL_WTHRESH) | 
			    E1000_TXDCTL_FULL_TX_DESC_WB;
			E1000_WRITE_REG(hw, TXDCTL(1), ctrl);
		}
		break;
	}

	if ((hw->mac_type == em_82573) || (hw->mac_type == em_82574)) {
		uint32_t gcr = E1000_READ_REG(hw, GCR);
		gcr |= E1000_GCR_L1_ACT_WITHOUT_L0S_RX;
		E1000_WRITE_REG(hw, GCR, gcr);
	}
	/*
	 * Clear all of the statistics registers (clear on read).  It is
	 * important that we do this after we have tried to establish link
	 * because the symbol error count will increment wildly if there is
	 * no link.
	 */
	em_clear_hw_cntrs(hw);
	/*
	 * ICH8 No-snoop bits are opposite polarity. Set to snoop by default
	 * after reset.
	 */
	if (IS_ICH8(hw->mac_type)) {
		if (hw->mac_type == em_ich8lan)
			snoop = PCI_EX_82566_SNOOP_ALL;
		else
			snoop = (u_int32_t) ~ (PCI_EX_NO_SNOOP_ALL);
			
		em_set_pci_ex_no_snoop(hw, snoop);
	}

	/* ungate DMA clock to avoid packet loss */
	if (hw->mac_type >= em_pch_tgp) {
		uint32_t fflt_dbg = E1000_READ_REG(hw, FFLT_DBG);
		fflt_dbg |= (1 << 12);
		E1000_WRITE_REG(hw, FFLT_DBG, fflt_dbg);
	}

	if (hw->device_id == E1000_DEV_ID_82546GB_QUAD_COPPER ||
	    hw->device_id == E1000_DEV_ID_82546GB_QUAD_COPPER_KSP3) {
		ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
		/*
		 * Relaxed ordering must be disabled to avoid a parity error
		 * crash in a PCI slot.
		 */
		ctrl_ext |= E1000_CTRL_EXT_RO_DIS;
		E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
	}
	return ret_val;
}

static int32_t
em_adjust_serdes_amplitude(struct em_hw *hw)
{
	uint16_t eeprom_data;
	int32_t  ret_val;
	DEBUGFUNC("em_adjust_serdes_amplitude");

	if (hw->media_type != em_media_type_internal_serdes ||
	    hw->mac_type >= em_82575)
		return E1000_SUCCESS;

	switch (hw->mac_type) {
	case em_82545_rev_3:
	case em_82546_rev_3:
		break;
	default:
		return E1000_SUCCESS;
	}

	ret_val = em_read_eeprom(hw, EEPROM_SERDES_AMPLITUDE, 1, &eeprom_data);
	if (ret_val) {
		return ret_val;
	}
	if (eeprom_data != EEPROM_RESERVED_WORD) {
		/* Adjust SERDES output amplitude only. */
		eeprom_data &= EEPROM_SERDES_AMPLITUDE_MASK;
		ret_val = em_write_phy_reg(hw, M88E1000_PHY_EXT_CTRL, 
		    eeprom_data);
		if (ret_val)
			return ret_val;
	}
	return E1000_SUCCESS;
}

static int32_t
em_setup_link(struct em_hw *hw)
{
	uint32_t ctrl_ext;
	int32_t  ret_val;
	uint16_t eeprom_data;
	uint16_t eeprom_control2_reg_offset;
	DEBUGFUNC("em_setup_link");

	eeprom_control2_reg_offset =
	    (hw->mac_type != em_icp_xxxx)
	    ? EEPROM_INIT_CONTROL2_REG
	    : EEPROM_INIT_CONTROL3_ICP_xxxx(hw->icp_xxxx_port_num);
	/*
	 * In the case of the phy reset being blocked, we already have a
	 * link. We do not have to set it up again.
	 */
	if (em_check_phy_reset_block(hw))
		return E1000_SUCCESS;
	/*
	 * Read and store word 0x0F of the EEPROM. This word contains bits
	 * that determine the hardware's default PAUSE (flow control) mode, a
	 * bit that determines whether the HW defaults to enabling or
	 * disabling auto-negotiation, and the direction of the SW defined
	 * pins. If there is no SW over-ride of the flow control setting,
	 * then the variable hw->fc will be initialized based on a value in
	 * the EEPROM.
	 */
	if (hw->fc == E1000_FC_DEFAULT) {
		switch (hw->mac_type) {
		case em_ich8lan:
		case em_ich9lan:
		case em_ich10lan:
		case em_pchlan:
		case em_pch2lan:
		case em_pch_lpt:
		case em_pch_spt:
		case em_pch_cnp:
		case em_pch_tgp:
		case em_pch_adp:
		case em_pch_mtp:
		case em_pch_ptp:
		case em_82573:
		case em_82574:
			hw->fc = E1000_FC_FULL;
			break;
		default:
			ret_val = em_read_eeprom(hw, 
			    eeprom_control2_reg_offset, 1, &eeprom_data);
			if (ret_val) {
				DEBUGOUT("EEPROM Read Error\n");
				return -E1000_ERR_EEPROM;
			}
			if ((eeprom_data & EEPROM_WORD0F_PAUSE_MASK) == 0)
				hw->fc = E1000_FC_NONE;
			else if ((eeprom_data & EEPROM_WORD0F_PAUSE_MASK) ==
			    EEPROM_WORD0F_ASM_DIR)
				hw->fc = E1000_FC_TX_PAUSE;
			else
				hw->fc = E1000_FC_FULL;
			break;
		}
	}
	/*
	 * We want to save off the original Flow Control configuration just
	 * in case we get disconnected and then reconnected into a different
	 * hub or switch with different Flow Control capabilities.
	 */
	if (hw->mac_type == em_82542_rev2_0)
		hw->fc &= (~E1000_FC_TX_PAUSE);

	if ((hw->mac_type < em_82543) && (hw->report_tx_early == 1))
		hw->fc &= (~E1000_FC_RX_PAUSE);

	hw->original_fc = hw->fc;

	DEBUGOUT1("After fix-ups FlowControl is now = %x\n", hw->fc);
	/*
	 * Take the 4 bits from EEPROM word 0x0F that determine the initial
	 * polarity value for the SW controlled pins, and setup the Extended
	 * Device Control reg with that info. This is needed because one of
	 * the SW controlled pins is used for signal detection.  So this
	 * should be done before em_setup_pcs_link() or em_phy_setup() is
	 * called.
	 */
	if (hw->mac_type == em_82543) {
		ret_val = em_read_eeprom(hw, EEPROM_INIT_CONTROL2_REG,
		    1, &eeprom_data);
		if (ret_val) {
			DEBUGOUT("EEPROM Read Error\n");
			return -E1000_ERR_EEPROM;
		}
		ctrl_ext = ((eeprom_data & EEPROM_WORD0F_SWPDIO_EXT) <<
		    SWDPIO__EXT_SHIFT);
		E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
	}
	/* Make sure we have a valid PHY */
	ret_val = em_detect_gig_phy(hw);
	if (ret_val) {
		DEBUGOUT("Error, did not detect valid phy.\n");
		if (hw->mac_type == em_icp_xxxx)
			return E1000_DEFER_INIT;
		else
			return ret_val;
	}
	DEBUGOUT1("Phy ID = %x \n", hw->phy_id);

	/* Call the necessary subroutine to configure the link. */
	switch (hw->media_type) {
	case em_media_type_copper:
	case em_media_type_oem:
		ret_val = em_setup_copper_link(hw);
		break;
	default:
		ret_val = em_setup_fiber_serdes_link(hw);
		break;
	}
	/*
	 * Initialize the flow control address, type, and PAUSE timer
	 * registers to their default values.  This is done even if flow
	 * control is disabled, because it does not hurt anything to
	 * initialize these registers.
	 */
	DEBUGOUT("Initializing the Flow Control address, type and timer regs\n"
	    );

	/*
         * FCAL/H and FCT are hardcoded to standard values in
         * em_ich8lan / em_ich9lan / em_ich10lan.
         */
	if (!IS_ICH8(hw->mac_type)) {
		E1000_WRITE_REG(hw, FCT, FLOW_CONTROL_TYPE);
		E1000_WRITE_REG(hw, FCAH, FLOW_CONTROL_ADDRESS_HIGH);
		E1000_WRITE_REG(hw, FCAL, FLOW_CONTROL_ADDRESS_LOW);
	}
	E1000_WRITE_REG(hw, FCTTV, hw->fc_pause_time);

	if (hw->phy_type == em_phy_82577 ||
	    hw->phy_type == em_phy_82578 ||
	    hw->phy_type == em_phy_82579 ||
	    hw->phy_type == em_phy_i217) {
		E1000_WRITE_REG(hw, FCRTV_PCH, 0x1000);
		em_write_phy_reg(hw, PHY_REG(BM_PORT_CTRL_PAGE, 27),
		    hw->fc_pause_time);
	}

	/*
	 * Set the flow control receive threshold registers.  Normally, these
	 * registers will be set to a default threshold that may be adjusted
	 * later by the driver's runtime code.  However, if the ability to
	 * transmit pause frames in not enabled, then these registers will be
	 * set to 0.
	 */
	if (!(hw->fc & E1000_FC_TX_PAUSE)) {
		E1000_WRITE_REG(hw, FCRTL, 0);
		E1000_WRITE_REG(hw, FCRTH, 0);
	} else {
		/*
		 * We need to set up the Receive Threshold high and low water
		 * marks as well as (optionally) enabling the transmission of
		 * XON frames.
		 */
		if (hw->fc_send_xon) {
			E1000_WRITE_REG(hw, FCRTL, (hw->fc_low_water 
			    | E1000_FCRTL_XONE));
			E1000_WRITE_REG(hw, FCRTH, hw->fc_high_water);
		} else {
			E1000_WRITE_REG(hw, FCRTL, hw->fc_low_water);
			E1000_WRITE_REG(hw, FCRTH, hw->fc_high_water);
		}
	}
	return ret_val;
}

static void
em_power_up_serdes_link_82575(struct em_hw *hw)
{
	uint32_t reg;

	if (hw->media_type != em_media_type_internal_serdes &&
	    hw->sgmii_active == FALSE)
		return;

	/* Enable PCS to turn on link */
	reg = E1000_READ_REG(hw, PCS_CFG0);
	reg |= E1000_PCS_CFG_PCS_EN;
	E1000_WRITE_REG(hw, PCS_CFG0, reg);

	/* Power up the laser */
	reg = E1000_READ_REG(hw, CTRL_EXT);
	reg &= ~E1000_CTRL_EXT_SDP3_DATA;
	E1000_WRITE_REG(hw, CTRL_EXT, reg);

	/* flush the write to verify completion */
	E1000_WRITE_FLUSH(hw);
	delay(5);
}

static int32_t
em_setup_fiber_serdes_link(struct em_hw *hw)
{
	uint32_t ctrl, ctrl_ext, reg;
	uint32_t status;
	uint32_t txcw = 0;
	uint32_t i;
	uint32_t signal = 0;
	int32_t  ret_val;
	DEBUGFUNC("em_setup_fiber_serdes_link");

	if (hw->media_type != em_media_type_internal_serdes &&
	    hw->sgmii_active == FALSE)
		return -E1000_ERR_CONFIG;

	/*
	 * On 82571 and 82572 Fiber connections, SerDes loopback mode
	 * persists until explicitly turned off or a power cycle is
	 * performed.  A read to the register does not indicate its status.
	 * Therefore, we ensure loopback mode is disabled during
	 * initialization.
	 */
	if (hw->mac_type == em_82571 || hw->mac_type == em_82572 ||
	    hw->mac_type >= em_82575)
		E1000_WRITE_REG(hw, SCTL, E1000_DISABLE_SERDES_LOOPBACK);

	if (hw->mac_type >= em_82575)
		em_power_up_serdes_link_82575(hw);
		
	/*
	 * On adapters with a MAC newer than 82544, SWDP 1 will be set when
	 * the optics detect a signal. On older adapters, it will be cleared
	 * when there is a signal.  This applies to fiber media only. If
	 * we're on serdes media, adjust the output amplitude to value set in
	 * the EEPROM.
	 */
	ctrl = E1000_READ_REG(hw, CTRL);
	if (hw->media_type == em_media_type_fiber)
		signal = (hw->mac_type > em_82544) ? E1000_CTRL_SWDPIN1 : 0;

	ret_val = em_adjust_serdes_amplitude(hw);
	if (ret_val)
		return ret_val;

	/* Take the link out of reset */
	ctrl &= ~(E1000_CTRL_LRST);

	if (hw->mac_type >= em_82575) {
		/* set both sw defined pins on 82575/82576*/
		ctrl |= E1000_CTRL_SWDPIN0 | E1000_CTRL_SWDPIN1;

		ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
		switch (ctrl_ext & E1000_CTRL_EXT_LINK_MODE_MASK) {
		case E1000_CTRL_EXT_LINK_MODE_1000BASE_KX:
		case E1000_CTRL_EXT_LINK_MODE_PCIE_SERDES:
			/* the backplane is always connected */
			reg = E1000_READ_REG(hw, PCS_LCTL);
			reg |= E1000_PCS_LCTL_FORCE_FCTRL;
			reg |= E1000_PCS_LCTL_FSV_1000 | E1000_PCS_LCTL_FDV_FULL;
			reg |= E1000_PCS_LCTL_FSD;        /* Force Speed */
			DEBUGOUT("Configuring Forced Link\n");
			E1000_WRITE_REG(hw, PCS_LCTL, reg);
			em_force_mac_fc(hw);
			hw->autoneg_failed = 0;
			return E1000_SUCCESS;
			break;
		default:
			/* Set switch control to serdes energy detect */
			reg = E1000_READ_REG(hw, CONNSW);
			reg |= E1000_CONNSW_ENRGSRC;
			E1000_WRITE_REG(hw, CONNSW, reg);
			break;
		}
	}

	/* Adjust VCO speed to improve BER performance */
	ret_val = em_set_vco_speed(hw);
	if (ret_val)
		return ret_val;

	em_config_collision_dist(hw);
	/*
	 * Check for a software override of the flow control settings, and
	 * setup the device accordingly.  If auto-negotiation is enabled,
	 * then software will have to set the "PAUSE" bits to the correct
	 * value in the Transmit Config Word Register (TXCW) and re-start
	 * auto-negotiation.  However, if auto-negotiation is disabled, then
	 * software will have to manually configure the two flow control
	 * enable bits in the CTRL register.
	 *
	 * The possible values of the "fc" parameter are: 0:  Flow control is
	 * completely disabled 1:  Rx flow control is enabled (we can receive
	 * pause frames, but not send pause frames). 2:  Tx flow control is
	 * enabled (we can send pause frames but we do not support receiving
	 * pause frames). 3:  Both Rx and TX flow control (symmetric) are
	 * enabled.
	 */
	switch (hw->fc) {
	case E1000_FC_NONE:
		/*
		 * Flow control is completely disabled by a software
		 * over-ride.
		 */
		txcw = (E1000_TXCW_ANE | E1000_TXCW_FD);
		break;
	case E1000_FC_RX_PAUSE:
		/*
		 * RX Flow control is enabled and TX Flow control is disabled
		 * by a software over-ride. Since there really isn't a way to
		 * advertise that we are capable of RX Pause ONLY, we will
		 * advertise that we support both symmetric and asymmetric RX
		 * PAUSE. Later, we will disable the adapter's ability to
		 * send PAUSE frames.
		 */
		txcw = (E1000_TXCW_ANE | E1000_TXCW_FD | 
		    E1000_TXCW_PAUSE_MASK);
		break;
	case E1000_FC_TX_PAUSE:
		/*
		 * TX Flow control is enabled, and RX Flow control is
		 * disabled, by a software over-ride.
		 */
		txcw = (E1000_TXCW_ANE | E1000_TXCW_FD | E1000_TXCW_ASM_DIR);
		break;
	case E1000_FC_FULL:
		/*
		 * Flow control (both RX and TX) is enabled by a software
		 * over-ride.
		 */
		txcw = (E1000_TXCW_ANE | E1000_TXCW_FD | 
		    E1000_TXCW_PAUSE_MASK);
		break;
	default:
		DEBUGOUT("Flow control param set incorrectly\n");
		return -E1000_ERR_CONFIG;
		break;
	}
	/*
	 * Since auto-negotiation is enabled, take the link out of reset (the
	 * link will be in reset, because we previously reset the chip). This
	 * will restart auto-negotiation.  If auto-negotiation is successful
	 * then the link-up status bit will be set and the flow control
	 * enable bits (RFCE and TFCE) will be set according to their
	 * negotiated value.
	 */
	DEBUGOUT("Auto-negotiation enabled\n");

	E1000_WRITE_REG(hw, TXCW, txcw);
	E1000_WRITE_REG(hw, CTRL, ctrl);
	E1000_WRITE_FLUSH(hw);

	hw->txcw = txcw;
	msec_delay(1);
	/*
	 * If we have a signal (the cable is plugged in) then poll for a
	 * "Link-Up" indication in the Device Status Register.  Time-out if a
	 * link isn't seen in 500 milliseconds seconds (Auto-negotiation
	 * should complete in less than 500 milliseconds even if the other
	 * end is doing it in SW). For internal serdes, we just assume a
	 * signal is present, then poll.
	 */
	if (hw->media_type == em_media_type_internal_serdes ||
	    (E1000_READ_REG(hw, CTRL) & E1000_CTRL_SWDPIN1) == signal) {
		DEBUGOUT("Looking for Link\n");
		for (i = 0; i < (LINK_UP_TIMEOUT / 10); i++) {
			msec_delay(10);
			status = E1000_READ_REG(hw, STATUS);
			if (status & E1000_STATUS_LU)
				break;
		}
		if (i == (LINK_UP_TIMEOUT / 10)) {
			DEBUGOUT("Never got a valid link from auto-neg!!!\n");
			hw->autoneg_failed = 1;
			/*
			 * AutoNeg failed to achieve a link, so we'll call
			 * em_check_for_link. This routine will force the
			 * link up if we detect a signal. This will allow us
			 * to communicate with non-autonegotiating link
			 * partners.
			 */
			ret_val = em_check_for_link(hw);
			if (ret_val) {
				DEBUGOUT("Error while checking for link\n");
				return ret_val;
			}
			hw->autoneg_failed = 0;
		} else {
			hw->autoneg_failed = 0;
			DEBUGOUT("Valid Link Found\n");
		}
	} else {
		DEBUGOUT("No Signal Detected\n");
	}
	return E1000_SUCCESS;
}

static int32_t
em_copper_link_preconfig(struct em_hw *hw)
{
	uint32_t ctrl;
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_copper_link_preconfig");

	ctrl = E1000_READ_REG(hw, CTRL);
	/*
	 * With 82543, we need to force speed and duplex on the MAC equal to
	 * what the PHY speed and duplex configuration is. In addition, we
	 * need to perform a hardware reset on the PHY to take it out of
	 * reset.
	 */
	if (hw->mac_type > em_82543) {
		ctrl |= E1000_CTRL_SLU;
		ctrl &= ~(E1000_CTRL_FRCSPD | E1000_CTRL_FRCDPX);
		E1000_WRITE_REG(hw, CTRL, ctrl);
	} else {
		ctrl |= (E1000_CTRL_FRCSPD | E1000_CTRL_FRCDPX | 
		    E1000_CTRL_SLU);
		E1000_WRITE_REG(hw, CTRL, ctrl);
		ret_val = em_phy_hw_reset(hw);
		if (ret_val)
			return ret_val;
	}

	/* Set PHY to class A mode (if necessary) */
	ret_val = em_set_phy_mode(hw);
	if (ret_val)
		return ret_val;

	if ((hw->mac_type == em_82545_rev_3) ||
	    (hw->mac_type == em_82546_rev_3)) {
		ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_CTRL, 
		    &phy_data);
		phy_data |= 0x00000008;
		ret_val = em_write_phy_reg(hw, M88E1000_PHY_SPEC_CTRL, 
		    phy_data);
	}
	if (hw->mac_type <= em_82543 ||
	    hw->mac_type == em_82541 || hw->mac_type == em_82547 ||
	    hw->mac_type == em_82541_rev_2 || hw->mac_type == em_82547_rev_2)
		hw->phy_reset_disable = FALSE;
	if ((hw->mac_type == em_82575 || hw->mac_type == em_82580 ||
	    hw->mac_type == em_82576 ||
	    hw->mac_type == em_i210 || hw->mac_type == em_i350) &&
	    hw->sgmii_active) {
		/* allow time for SFP cage time to power up phy */
		msec_delay(300);

		/*
		 * SFP documentation requires the following to configure the SFP module
		 * to work on SGMII.  No further documentation is given.
		 */
		em_write_phy_reg(hw, 0x1B, 0x8084);
		em_phy_hw_reset(hw);
	}

	return E1000_SUCCESS;
}

static int32_t
em_copper_link_igp_setup(struct em_hw *hw)
{
	uint32_t led_ctrl;
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_copper_link_igp_setup");

	if (hw->phy_reset_disable)
		return E1000_SUCCESS;

	ret_val = em_phy_reset(hw);
	if (ret_val) {
		DEBUGOUT("Error Resetting the PHY\n");
		return ret_val;
	}
	/* Wait 15ms for MAC to configure PHY from eeprom settings */
	msec_delay(15);
	if (hw->mac_type != em_ich8lan &&
	    hw->mac_type != em_ich9lan &&
	    hw->mac_type != em_ich10lan) {
		/* Configure activity LED after PHY reset */
		led_ctrl = E1000_READ_REG(hw, LEDCTL);
		led_ctrl &= IGP_ACTIVITY_LED_MASK;
		led_ctrl |= (IGP_ACTIVITY_LED_ENABLE | IGP_LED3_MODE);
		E1000_WRITE_REG(hw, LEDCTL, led_ctrl);
	}
	/* The NVM settings will configure LPLU in D3 for IGP2 and IGP3 PHYs */
	if (hw->phy_type == em_phy_igp) {
		/* disable lplu d3 during driver init */
		ret_val = em_set_d3_lplu_state(hw, FALSE);
		if (ret_val) {
			DEBUGOUT("Error Disabling LPLU D3\n");
			return ret_val;
		}
	}
	/* disable lplu d0 during driver init */
	if (hw->mac_type >= em_pchlan)
		ret_val = em_set_lplu_state_pchlan(hw, FALSE);
	else
		ret_val = em_set_d0_lplu_state(hw, FALSE);
	if (ret_val) {
		DEBUGOUT("Error Disabling LPLU D0\n");
		return ret_val;
	}
	/* Configure mdi-mdix settings */
	ret_val = em_read_phy_reg(hw, IGP01E1000_PHY_PORT_CTRL, &phy_data);
	if (ret_val)
		return ret_val;

	if ((hw->mac_type == em_82541) || (hw->mac_type == em_82547)) {
		hw->dsp_config_state = em_dsp_config_disabled;
		/* Force MDI for earlier revs of the IGP PHY */
		phy_data &= ~(IGP01E1000_PSCR_AUTO_MDIX | 
		    IGP01E1000_PSCR_FORCE_MDI_MDIX);
		hw->mdix = 1;

	} else {
		hw->dsp_config_state = em_dsp_config_enabled;
		phy_data &= ~IGP01E1000_PSCR_AUTO_MDIX;

		switch (hw->mdix) {
		case 1:
			phy_data &= ~IGP01E1000_PSCR_FORCE_MDI_MDIX;
			break;
		case 2:
			phy_data |= IGP01E1000_PSCR_FORCE_MDI_MDIX;
			break;
		case 0:
		default:
			phy_data |= IGP01E1000_PSCR_AUTO_MDIX;
			break;
		}
	}
	ret_val = em_write_phy_reg(hw, IGP01E1000_PHY_PORT_CTRL, phy_data);
	if (ret_val)
		return ret_val;

	/* set auto-master slave resolution settings */
	if (hw->autoneg) {
		em_ms_type phy_ms_setting = hw->master_slave;
		if (hw->ffe_config_state == em_ffe_config_active)
			hw->ffe_config_state = em_ffe_config_enabled;

		if (hw->dsp_config_state == em_dsp_config_activated)
			hw->dsp_config_state = em_dsp_config_enabled;
		/*
		 * when autonegotiation advertisement is only 1000Mbps then
		 * we should disable SmartSpeed and enable Auto MasterSlave
		 * resolution as hardware default.
		 */
		if (hw->autoneg_advertised == ADVERTISE_1000_FULL) {
			/* Disable SmartSpeed */
			ret_val = em_read_phy_reg(hw, 
			    IGP01E1000_PHY_PORT_CONFIG, &phy_data);
			if (ret_val)
				return ret_val;

			phy_data &= ~IGP01E1000_PSCFR_SMART_SPEED;
			ret_val = em_write_phy_reg(hw, 
			    IGP01E1000_PHY_PORT_CONFIG, phy_data);
			if (ret_val)
				return ret_val;
			/* Set auto Master/Slave resolution process */
			ret_val = em_read_phy_reg(hw, PHY_1000T_CTRL, 
			    &phy_data);
			if (ret_val)
				return ret_val;

			phy_data &= ~CR_1000T_MS_ENABLE;
			ret_val = em_write_phy_reg(hw, PHY_1000T_CTRL, 
			    phy_data);
			if (ret_val)
				return ret_val;
		}
		ret_val = em_read_phy_reg(hw, PHY_1000T_CTRL, &phy_data);
		if (ret_val)
			return ret_val;

		/* load defaults for future use */
		hw->original_master_slave = (phy_data & CR_1000T_MS_ENABLE) ?
		    ((phy_data & CR_1000T_MS_VALUE) ? em_ms_force_master : 
		    em_ms_force_slave) : em_ms_auto;

		switch (phy_ms_setting) {
		case em_ms_force_master:
			phy_data |= (CR_1000T_MS_ENABLE | CR_1000T_MS_VALUE);
			break;
		case em_ms_force_slave:
			phy_data |= CR_1000T_MS_ENABLE;
			phy_data &= ~(CR_1000T_MS_VALUE);
			break;
		case em_ms_auto:
			phy_data &= ~CR_1000T_MS_ENABLE;
			break;
		default:
			break;
		}
		ret_val = em_write_phy_reg(hw, PHY_1000T_CTRL, phy_data);
		if (ret_val)
			return ret_val;
	}
	return E1000_SUCCESS;
}

static int32_t
em_copper_link_ggp_setup(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t phy_data;
	uint32_t reg_data;
	DEBUGFUNC("em_copper_link_ggp_setup");

	if (!hw->phy_reset_disable) {

		/* Enable CRS on TX for half-duplex operation. */
		ret_val = em_read_phy_reg(hw, GG82563_PHY_MAC_SPEC_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data |= GG82563_MSCR_ASSERT_CRS_ON_TX;
		/* Use 25MHz for both link down and 1000BASE-T for Tx clock */
		phy_data |= GG82563_MSCR_TX_CLK_1000MBPS_25MHZ;

		ret_val = em_write_phy_reg(hw, GG82563_PHY_MAC_SPEC_CTRL,
		    phy_data);
		if (ret_val)
			return ret_val;
		/*
		 * Options: MDI/MDI-X = 0 (default) 0 - Auto for all speeds 1
		 * - MDI mode 2 - MDI-X mode 3 - Auto for 1000Base-T only
		 * (MDI-X for 10/100Base-T modes)
		 */
		ret_val = em_read_phy_reg(hw, GG82563_PHY_SPEC_CTRL,
		    &phy_data);

		if (ret_val)
			return ret_val;

		phy_data &= ~GG82563_PSCR_CROSSOVER_MODE_MASK;

		switch (hw->mdix) {
		case 1:
			phy_data |= GG82563_PSCR_CROSSOVER_MODE_MDI;
			break;
		case 2:
			phy_data |= GG82563_PSCR_CROSSOVER_MODE_MDIX;
			break;
		case 0:
		default:
			phy_data |= GG82563_PSCR_CROSSOVER_MODE_AUTO;
			break;
		}
		/*
		 * Options: disable_polarity_correction = 0 (default)
		 * Automatic Correction for Reversed Cable Polarity 0 -
		 * Disabled 1 - Enabled
		 */
		phy_data &= ~GG82563_PSCR_POLARITY_REVERSAL_DISABLE;
		if (hw->disable_polarity_correction == 1)
			phy_data |= GG82563_PSCR_POLARITY_REVERSAL_DISABLE;
		ret_val = em_write_phy_reg(hw, GG82563_PHY_SPEC_CTRL,
		    phy_data);

		if (ret_val)
			return ret_val;

		/* SW Reset the PHY so all changes take effect */
		ret_val = em_phy_reset(hw);
		if (ret_val) {
			DEBUGOUT("Error Resetting the PHY\n");
			return ret_val;
		}
	}			/* phy_reset_disable */
	if (hw->mac_type == em_80003es2lan) {
		/* Bypass RX and TX FIFO's */
		ret_val = em_write_kmrn_reg(hw, 
		    E1000_KUMCTRLSTA_OFFSET_FIFO_CTRL,
		    E1000_KUMCTRLSTA_FIFO_CTRL_RX_BYPASS |
		    E1000_KUMCTRLSTA_FIFO_CTRL_TX_BYPASS);
		if (ret_val)
			return ret_val;

		ret_val = em_read_phy_reg(hw, GG82563_PHY_SPEC_CTRL_2, 
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data &= ~GG82563_PSCR2_REVERSE_AUTO_NEG;
		ret_val = em_write_phy_reg(hw, GG82563_PHY_SPEC_CTRL_2, 
		    phy_data);

		if (ret_val)
			return ret_val;

		reg_data = E1000_READ_REG(hw, CTRL_EXT);
		reg_data &= ~(E1000_CTRL_EXT_LINK_MODE_MASK);
		E1000_WRITE_REG(hw, CTRL_EXT, reg_data);

		ret_val = em_read_phy_reg(hw, GG82563_PHY_PWR_MGMT_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;
		/*
		 * Do not init these registers when the HW is in IAMT mode,
		 * since the firmware will have already initialized them. We
		 * only initialize them if the HW is not in IAMT mode.
		 */
		if (em_check_mng_mode(hw) == FALSE) {
			/* Enable Electrical Idle on the PHY */
			phy_data |= GG82563_PMCR_ENABLE_ELECTRICAL_IDLE;
			ret_val = em_write_phy_reg(hw, 
			    GG82563_PHY_PWR_MGMT_CTRL, phy_data);
			if (ret_val)
				return ret_val;

			ret_val = em_read_phy_reg(hw, 
			    GG82563_PHY_KMRN_MODE_CTRL, &phy_data);
			if (ret_val)
				return ret_val;

			phy_data &= ~GG82563_KMCR_PASS_FALSE_CARRIER;
			ret_val = em_write_phy_reg(hw, 
			    GG82563_PHY_KMRN_MODE_CTRL, phy_data);

			if (ret_val)
				return ret_val;
		}
		/*
		 * Workaround: Disable padding in Kumeran interface in the
		 * MAC and in the PHY to avoid CRC errors.
		 */
		ret_val = em_read_phy_reg(hw, GG82563_PHY_INBAND_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;
		phy_data |= GG82563_ICR_DIS_PADDING;
		ret_val = em_write_phy_reg(hw, GG82563_PHY_INBAND_CTRL, 
		    phy_data);
		if (ret_val)
			return ret_val;
	}
	return E1000_SUCCESS;
}

static int32_t
em_copper_link_mgp_setup(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_copper_link_mgp_setup");

	if (hw->phy_reset_disable)
		return E1000_SUCCESS;

	/* disable lplu d0 during driver init */
	if (hw->mac_type >= em_pchlan)
		ret_val = em_set_lplu_state_pchlan(hw, FALSE);

	/* Enable CRS on TX. This must be set for half-duplex operation. */
	ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_CTRL, &phy_data);
	if (ret_val)
		return ret_val;

	if (hw->phy_id == M88E1141_E_PHY_ID) {
		phy_data |= 0x00000008;
		ret_val = em_write_phy_reg(hw, M88E1000_PHY_SPEC_CTRL, 
		    phy_data);
		if (ret_val)
			return ret_val;

		ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_CTRL, 
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data &= ~M88E1000_PSCR_ASSERT_CRS_ON_TX;

	}
	/* For BM PHY this bit is downshift enable */
	else if (hw->phy_type != em_phy_bm)
		phy_data |= M88E1000_PSCR_ASSERT_CRS_ON_TX;
	/*
	 * Options: MDI/MDI-X = 0 (default) 0 - Auto for all speeds 1 - MDI
	 * mode 2 - MDI-X mode 3 - Auto for 1000Base-T only (MDI-X for
	 * 10/100Base-T modes)
	 */
	phy_data &= ~M88E1000_PSCR_AUTO_X_MODE;

	switch (hw->mdix) {
	case 1:
		phy_data |= M88E1000_PSCR_MDI_MANUAL_MODE;
		break;
	case 2:
		phy_data |= M88E1000_PSCR_MDIX_MANUAL_MODE;
		break;
	case 3:
		phy_data |= M88E1000_PSCR_AUTO_X_1000T;
		break;
	case 0:
	default:
		phy_data |= M88E1000_PSCR_AUTO_X_MODE;
		break;
	}
	/*
	 * Options: disable_polarity_correction = 0 (default) Automatic
	 * Correction for Reversed Cable Polarity 0 - Disabled 1 - Enabled
	 */
	phy_data &= ~M88E1000_PSCR_POLARITY_REVERSAL;
	if (hw->disable_polarity_correction == 1)
		phy_data |= M88E1000_PSCR_POLARITY_REVERSAL;

	/* Enable downshift on BM (disabled by default) */
	if (hw->phy_type == em_phy_bm)
		phy_data |= BME1000_PSCR_ENABLE_DOWNSHIFT;

	ret_val = em_write_phy_reg(hw, M88E1000_PHY_SPEC_CTRL, phy_data);
	if (ret_val)
		return ret_val;

	if (((hw->phy_type == em_phy_m88) &&
	    (hw->phy_revision < M88E1011_I_REV_4) &&
	    (hw->phy_id != BME1000_E_PHY_ID)) ||
	    (hw->phy_type == em_phy_oem)) {
		/*
		 * Force TX_CLK in the Extended PHY Specific Control Register
		 * to 25MHz clock.
		 */
		ret_val = em_read_phy_reg(hw, M88E1000_EXT_PHY_SPEC_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;

		if (hw->phy_type == em_phy_oem) {
			phy_data |= M88E1000_EPSCR_TX_TIME_CTRL;
			phy_data |= M88E1000_EPSCR_RX_TIME_CTRL;
		}
		phy_data |= M88E1000_EPSCR_TX_CLK_25;

		if ((hw->phy_revision == E1000_REVISION_2) &&
		    (hw->phy_id == M88E1111_I_PHY_ID)) {
			/* Vidalia Phy, set the downshift counter to 5x */
			phy_data &= ~(M88EC018_EPSCR_DOWNSHIFT_COUNTER_MASK);
			phy_data |= M88EC018_EPSCR_DOWNSHIFT_COUNTER_5X;
			ret_val = em_write_phy_reg(hw,
			    M88E1000_EXT_PHY_SPEC_CTRL, phy_data);
			if (ret_val)
				return ret_val;
		} else {
			/* Configure Master and Slave downshift values */
			phy_data &= ~(M88E1000_EPSCR_MASTER_DOWNSHIFT_MASK |
			    M88E1000_EPSCR_SLAVE_DOWNSHIFT_MASK);
			phy_data |= (M88E1000_EPSCR_MASTER_DOWNSHIFT_1X |
			    M88E1000_EPSCR_SLAVE_DOWNSHIFT_1X);
			ret_val = em_write_phy_reg(hw,
			    M88E1000_EXT_PHY_SPEC_CTRL, phy_data);
			if (ret_val)
				return ret_val;
		}
	}
	if ((hw->phy_type == em_phy_bm) && (hw->phy_revision == 1)) {
		/*
	    	 * Set PHY page 0, register 29 to 0x0003
	         * The next two writes are supposed to lower BER for gig
	         * connection
		 */
		ret_val = em_write_phy_reg(hw, BM_REG_BIAS1, 0x0003);
		if (ret_val)
			return ret_val;

		/* Set PHY page 0, register 30 to 0x0000 */
		ret_val = em_write_phy_reg(hw, BM_REG_BIAS2, 0x0000);
		if (ret_val)
			return ret_val;
	}
	if (hw->phy_type == em_phy_82578) {
		ret_val = em_read_phy_reg(hw, M88E1000_EXT_PHY_SPEC_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;

		/* 82578 PHY - set the downshift count to 1x. */
		phy_data |= I82578_EPSCR_DOWNSHIFT_ENABLE;
		phy_data &= ~I82578_EPSCR_DOWNSHIFT_COUNTER_MASK;
		ret_val = em_write_phy_reg(hw, M88E1000_EXT_PHY_SPEC_CTRL,
		    phy_data);
		if (ret_val)
			return ret_val;
	}
	/* SW Reset the PHY so all changes take effect */
	ret_val = em_phy_reset(hw);
	if (ret_val) {
		DEBUGOUT("Error Resetting the PHY\n");
		return ret_val;
	}
	return E1000_SUCCESS;
}

static int32_t
em_copper_link_82577_setup(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t phy_data;
	uint32_t led_ctl;
	DEBUGFUNC("em_copper_link_82577_setup");

	if (hw->phy_reset_disable)
		return E1000_SUCCESS;

	/* Enable CRS on TX for half-duplex operation. */
	ret_val = em_read_phy_reg(hw, I82577_PHY_CFG_REG, &phy_data);
	if (ret_val)
		return ret_val;

	phy_data |= I82577_PHY_CFG_ENABLE_CRS_ON_TX |
	    I82577_PHY_CFG_ENABLE_DOWNSHIFT;

	ret_val = em_write_phy_reg(hw, I82577_PHY_CFG_REG, phy_data);
	if (ret_val)
		return ret_val;

	/* Wait 15ms for MAC to configure PHY from eeprom settings */
	msec_delay(15);
	led_ctl = hw->ledctl_mode1;

	/* disable lplu d0 during driver init */
	ret_val = em_set_lplu_state_pchlan(hw, FALSE);
	if (ret_val) {
		DEBUGOUT("Error Disabling LPLU D0\n");
		return ret_val;
	}

	E1000_WRITE_REG(hw, LEDCTL, led_ctl);

	return E1000_SUCCESS;
}

static int32_t
em_copper_link_82580_setup(struct em_hw *hw)
{
	int32_t ret_val;
	uint16_t phy_data;

	if (hw->phy_reset_disable)
		return E1000_SUCCESS;

	ret_val = em_phy_reset(hw);
	if (ret_val)
		goto out;

	/* Enable CRS on TX. This must be set for half-duplex operation. */
	ret_val = em_read_phy_reg(hw, I82580_CFG_REG, &phy_data);
	if (ret_val)
		goto out;

	phy_data |= I82580_CFG_ASSERT_CRS_ON_TX |
	    I82580_CFG_ENABLE_DOWNSHIFT;

	ret_val = em_write_phy_reg(hw, I82580_CFG_REG, phy_data);

out:
	return ret_val;
}

static int32_t
em_copper_link_rtl8211_setup(struct em_hw *hw)
{
	int32_t ret_val;
	uint16_t phy_data;

	DEBUGFUNC("em_copper_link_rtl8211_setup: begin");

	if (!hw) {
		return -1;
	}
	/* SW Reset the PHY so all changes take effect */
	em_phy_hw_reset(hw);

	/* Enable CRS on TX. This must be set for half-duplex operation. */
	phy_data = 0;

	ret_val = em_read_phy_reg_ex(hw, RGEPHY_CR, &phy_data);
	if (ret_val) {
		printf("Unable to read RGEPHY_CR register\n");
		return ret_val;
	}
	DEBUGOUT3("RTL8211: Rx phy_id=%X addr=%X SPEC_CTRL=%X\n", hw->phy_id,
	    hw->phy_addr, phy_data);
	phy_data |= RGEPHY_CR_ASSERT_CRS;

	ret_val = em_write_phy_reg_ex(hw, RGEPHY_CR, phy_data);
	if (ret_val) {
		printf("Unable to write RGEPHY_CR register\n");
		return ret_val;
	}

	phy_data = 0; /* LED Control Register 0x18 */
	ret_val = em_read_phy_reg_ex(hw, RGEPHY_LC, &phy_data);
	if (ret_val) {
		printf("Unable to read RGEPHY_LC register\n");
		return ret_val;
	}

	phy_data &= 0x80FF; /* bit-15=0 disable, clear bit 8-10 */
	ret_val = em_write_phy_reg_ex(hw, RGEPHY_LC, phy_data);
	if (ret_val) {
		printf("Unable to write RGEPHY_LC register\n");
		return ret_val;
	}
	/* LED Control and Definition Register 0x11, PHY spec status reg */
	phy_data = 0;
	ret_val = em_read_phy_reg_ex(hw, RGEPHY_SR, &phy_data);
	if (ret_val) {
		printf("Unable to read RGEPHY_SR register\n");
		return ret_val;
	}

	phy_data |= 0x0010; /* LED active Low */
	ret_val = em_write_phy_reg_ex(hw, RGEPHY_SR, phy_data);
	if (ret_val) {
		printf("Unable to write RGEPHY_SR register\n");
		return ret_val;
	}

	phy_data = 0;
	ret_val = em_read_phy_reg_ex(hw, RGEPHY_SR, &phy_data);
	if (ret_val) {
		printf("Unable to read RGEPHY_SR register\n");
		return ret_val;
	}

	/* Switch to Page2 */
	phy_data = RGEPHY_PS_PAGE_2;
	ret_val = em_write_phy_reg_ex(hw, RGEPHY_PS, phy_data);
	if (ret_val) {
		printf("Unable to write PHY RGEPHY_PS register\n");
		return ret_val;
	}

	phy_data = 0x0000;
	ret_val = em_write_phy_reg_ex(hw, RGEPHY_LC_P2, phy_data);
	if (ret_val) {
		printf("Unable to write RGEPHY_LC_P2 register\n");
		return ret_val;
	}
	usec_delay(5);


	/* LED Configuration Control Reg for setting for 0x1A Register */
	phy_data = 0;
	ret_val = em_read_phy_reg_ex(hw, RGEPHY_LC_P2, &phy_data);
	if (ret_val) {
		printf("Unable to read RGEPHY_LC_P2 register\n");
		return ret_val;
	}

	phy_data &= 0xF000;
	phy_data |= 0x0F24;
	ret_val = em_write_phy_reg_ex(hw, RGEPHY_LC_P2, phy_data);
	if (ret_val) {
		printf("Unable to write RGEPHY_LC_P2 register\n");
		return ret_val;
	}
	phy_data = 0;
	ret_val= em_read_phy_reg_ex(hw, RGEPHY_LC_P2, &phy_data);
	if (ret_val) {
		printf("Unable to read RGEPHY_LC_P2 register\n");
		return ret_val;
	}
	DEBUGOUT1("RTL8211:ReadBack for check, LED_CFG->data=%X\n", phy_data);


	/* After setting Page2, go back to Page 0 */
	phy_data = 0;
	ret_val = em_write_phy_reg_ex(hw, RGEPHY_PS, phy_data);
	if (ret_val) {
		printf("Unable to write PHY RGEPHY_PS register\n");
		return ret_val;
	}

	/* pulse stretching= 42-84ms, blink rate=84mm */
	phy_data = 0x140 | RGEPHY_LC_PULSE_42MS | RGEPHY_LC_LINK | 
	    RGEPHY_LC_DUPLEX | RGEPHY_LC_RX;

	ret_val = em_write_phy_reg_ex(hw, RGEPHY_LC, phy_data);
	if (ret_val) {
		printf("Unable to write RGEPHY_LC register\n");
		return ret_val;
	}
	return E1000_SUCCESS;
}

static int32_t
em_copper_link_autoneg(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_copper_link_autoneg");
	/*
	 * Perform some bounds checking on the hw->autoneg_advertised
	 * parameter.  If this variable is zero, then set it to the default.
	 */
	hw->autoneg_advertised &= AUTONEG_ADVERTISE_SPEED_DEFAULT;
	/*
	 * If autoneg_advertised is zero, we assume it was not defaulted by
	 * the calling code so we set to advertise full capability.
	 */
	if (hw->autoneg_advertised == 0)
		hw->autoneg_advertised = AUTONEG_ADVERTISE_SPEED_DEFAULT;

	/* IFE phy only supports 10/100 */
	if (hw->phy_type == em_phy_ife)
		hw->autoneg_advertised &= AUTONEG_ADVERTISE_10_100_ALL;

	DEBUGOUT("Reconfiguring auto-neg advertisement params\n");
	ret_val = em_phy_setup_autoneg(hw);
	if (ret_val) {
		DEBUGOUT("Error Setting up Auto-Negotiation\n");
		return ret_val;
	}
	DEBUGOUT("Restarting Auto-Neg\n");
	/*
	 * Restart auto-negotiation by setting the Auto Neg Enable bit and
	 * the Auto Neg Restart bit in the PHY control register.
	 */
	ret_val = em_read_phy_reg(hw, PHY_CTRL, &phy_data);
	if (ret_val)
		return ret_val;

	phy_data |= (MII_CR_AUTO_NEG_EN | MII_CR_RESTART_AUTO_NEG);
	ret_val = em_write_phy_reg(hw, PHY_CTRL, phy_data);
	if (ret_val)
		return ret_val;
	/*
	 * Does the user want to wait for Auto-Neg to complete here, or check
	 * at a later time (for example, callback routine).
	 */
	if (hw->wait_autoneg_complete) {
		ret_val = em_wait_autoneg(hw);
		if (ret_val) {
			DEBUGOUT("Error while waiting for autoneg to complete\n"
			    );
			return ret_val;
		}
	}
	hw->get_link_status = TRUE;

	return E1000_SUCCESS;
}

static int32_t
em_copper_link_postconfig(struct em_hw *hw)
{
	int32_t ret_val;
	DEBUGFUNC("em_copper_link_postconfig");

	if (hw->mac_type >= em_82544 &&
	    hw->mac_type != em_icp_xxxx) {
		em_config_collision_dist(hw);
	} else {
		ret_val = em_config_mac_to_phy(hw);
		if (ret_val) {
			DEBUGOUT("Error configuring MAC to PHY settings\n");
			return ret_val;
		}
	}
	ret_val = em_config_fc_after_link_up(hw);
	if (ret_val) {
		DEBUGOUT("Error Configuring Flow Control\n");
		return ret_val;
	}
	/* Config DSP to improve Giga link quality */
	if (hw->phy_type == em_phy_igp) {
		ret_val = em_config_dsp_after_link_change(hw, TRUE);
		if (ret_val) {
			DEBUGOUT("Error Configuring DSP after link up\n");
			return ret_val;
		}
	}
	return E1000_SUCCESS;
}

static int32_t
em_setup_copper_link(struct em_hw *hw)
{
	int32_t         ret_val;
	uint16_t        i;
	uint16_t        phy_data;
	uint16_t        reg_data;
	DEBUGFUNC("em_setup_copper_link");

	switch (hw->mac_type) {
	case em_80003es2lan:
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
	case em_pch_lpt:
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		/*
		 * Set the mac to wait the maximum time between each
		 * iteration and increase the max iterations when polling the
		 * phy; this fixes erroneous timeouts at 10Mbps.
		 */
		ret_val = em_write_kmrn_reg(hw, GG82563_REG(0x34, 4), 0xFFFF);
		if (ret_val)
			return ret_val;
		ret_val = em_read_kmrn_reg(hw, GG82563_REG(0x34, 9), 
		    &reg_data);
		if (ret_val)
			return ret_val;
		reg_data |= 0x3F;
		ret_val = em_write_kmrn_reg(hw, GG82563_REG(0x34, 9), 
		    reg_data);
		if (ret_val)
			return ret_val;
	default:
		break;
	}

	/* Check if it is a valid PHY and set PHY mode if necessary. */
	ret_val = em_copper_link_preconfig(hw);
	if (ret_val)
		return ret_val;

	switch (hw->mac_type) {
	case em_80003es2lan:
		/* Kumeran registers are written-only */
		reg_data = 
		    E1000_KUMCTRLSTA_INB_CTRL_LINK_STATUS_TX_TIMEOUT_DEFAULT;
		reg_data |= E1000_KUMCTRLSTA_INB_CTRL_DIS_PADDING;
		ret_val = em_write_kmrn_reg(hw, 
		    E1000_KUMCTRLSTA_OFFSET_INB_CTRL, reg_data);
		if (ret_val)
			return ret_val;
		break;
	default:
		break;
	}

	if (hw->phy_type == em_phy_igp ||
	    hw->phy_type == em_phy_igp_3 ||
	    hw->phy_type == em_phy_igp_2) {
		ret_val = em_copper_link_igp_setup(hw);
		if (ret_val)
			return ret_val;
	} else if (hw->phy_type == em_phy_m88 ||
	    hw->phy_type == em_phy_bm ||
	    hw->phy_type == em_phy_oem ||
	    hw->phy_type == em_phy_82578) {
		ret_val = em_copper_link_mgp_setup(hw);
		if (ret_val)
			return ret_val;
	} else if (hw->phy_type == em_phy_gg82563) {
		ret_val = em_copper_link_ggp_setup(hw);
		if (ret_val)
			return ret_val;
	} else if (hw->phy_type == em_phy_82577 ||
		hw->phy_type == em_phy_82579 ||
		hw->phy_type == em_phy_i217) {
		ret_val = em_copper_link_82577_setup(hw);
		if (ret_val)
			return ret_val;
	} else if (hw->phy_type == em_phy_82580) {
		ret_val = em_copper_link_82580_setup(hw);
		if (ret_val)
			return ret_val;
	} else if (hw->phy_type == em_phy_rtl8211) {
		ret_val = em_copper_link_rtl8211_setup(hw);
		if (ret_val)
			return ret_val;
	}
	if (hw->autoneg) {
		/*
		 * Setup autoneg and flow control advertisement and perform
		 * autonegotiation
		 */
		ret_val = em_copper_link_autoneg(hw);
		if (ret_val)
			return ret_val;
	} else {
		/*
		 * PHY will be set to 10H, 10F, 100H,or 100F depending on
		 * value from forced_speed_duplex.
		 */
		DEBUGOUT("Forcing speed and duplex\n");
		ret_val = em_phy_force_speed_duplex(hw);
		if (ret_val) {
			DEBUGOUT("Error Forcing Speed and Duplex\n");
			return ret_val;
		}
	}
	/*
	 * Check link status. Wait up to 100 microseconds for link to become
	 * valid.
	 */
	for (i = 0; i < 10; i++) {
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);
		if (ret_val)
			return ret_val;
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);
		if (ret_val)
			return ret_val;

		hw->icp_xxxx_is_link_up = (phy_data & MII_SR_LINK_STATUS) != 0;

		if (phy_data & MII_SR_LINK_STATUS) {
			/* Config the MAC and PHY after link is up */
			ret_val = em_copper_link_postconfig(hw);
			if (ret_val)
				return ret_val;

			DEBUGOUT("Valid link established!!!\n");
			return E1000_SUCCESS;
		}
		usec_delay(10);
	}

	DEBUGOUT("Unable to establish link!!!\n");
	return E1000_SUCCESS;
}

static int32_t
em_configure_kmrn_for_10_100(struct em_hw *hw, uint16_t duplex)
{
	int32_t  ret_val = E1000_SUCCESS;
	uint32_t tipg;
	uint16_t reg_data;
	DEBUGFUNC("em_configure_kmrn_for_10_100");

	reg_data = E1000_KUMCTRLSTA_HD_CTRL_10_100_DEFAULT;
	ret_val = em_write_kmrn_reg(hw, E1000_KUMCTRLSTA_OFFSET_HD_CTRL,
	    reg_data);
	if (ret_val)
		return ret_val;

	/* Configure Transmit Inter-Packet Gap */
	tipg = E1000_READ_REG(hw, TIPG);
	tipg &= ~E1000_TIPG_IPGT_MASK;
	tipg |= DEFAULT_80003ES2LAN_TIPG_IPGT_10_100;
	E1000_WRITE_REG(hw, TIPG, tipg);

	ret_val = em_read_phy_reg(hw, GG82563_PHY_KMRN_MODE_CTRL, &reg_data);

	if (ret_val)
		return ret_val;

	if (duplex == HALF_DUPLEX)
		reg_data |= GG82563_KMCR_PASS_FALSE_CARRIER;
	else
		reg_data &= ~GG82563_KMCR_PASS_FALSE_CARRIER;

	ret_val = em_write_phy_reg(hw, GG82563_PHY_KMRN_MODE_CTRL, reg_data);

	return ret_val;
}

static int32_t
em_configure_kmrn_for_1000(struct em_hw *hw)
{
	int32_t  ret_val = E1000_SUCCESS;
	uint16_t reg_data;
	uint32_t tipg;
	DEBUGFUNC("em_configure_kmrn_for_1000");

	reg_data = E1000_KUMCTRLSTA_HD_CTRL_1000_DEFAULT;
	ret_val = em_write_kmrn_reg(hw, E1000_KUMCTRLSTA_OFFSET_HD_CTRL,
	    reg_data);
	if (ret_val)
		return ret_val;

	/* Configure Transmit Inter-Packet Gap */
	tipg = E1000_READ_REG(hw, TIPG);
	tipg &= ~E1000_TIPG_IPGT_MASK;
	tipg |= DEFAULT_80003ES2LAN_TIPG_IPGT_1000;
	E1000_WRITE_REG(hw, TIPG, tipg);

	ret_val = em_read_phy_reg(hw, GG82563_PHY_KMRN_MODE_CTRL, &reg_data);

	if (ret_val)
		return ret_val;

	reg_data &= ~GG82563_KMCR_PASS_FALSE_CARRIER;
	ret_val = em_write_phy_reg(hw, GG82563_PHY_KMRN_MODE_CTRL, reg_data);

	return ret_val;
}

static int32_t
em_phy_setup_autoneg(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t mii_autoneg_adv_reg;
	uint16_t mii_1000t_ctrl_reg;
	DEBUGFUNC("em_phy_setup_autoneg");

	/* Read the MII Auto-Neg Advertisement Register (Address 4). */
	ret_val = em_read_phy_reg(hw, PHY_AUTONEG_ADV, &mii_autoneg_adv_reg);
	if (ret_val)
		return ret_val;

	if (hw->phy_type != em_phy_ife) {
		/* Read the MII 1000Base-T Control Register (Address 9). */
		ret_val = em_read_phy_reg(hw, PHY_1000T_CTRL, 
		    &mii_1000t_ctrl_reg);
		if (ret_val)
			return ret_val;
	} else
		mii_1000t_ctrl_reg = 0;
	/*
	 * Need to parse both autoneg_advertised and fc and set up the
	 * appropriate PHY registers.  First we will parse for
	 * autoneg_advertised software override.  Since we can advertise a
	 * plethora of combinations, we need to check each bit individually.
	 */
	/*
	 * First we clear all the 10/100 mb speed bits in the Auto-Neg
	 * Advertisement Register (Address 4) and the 1000 mb speed bits in
	 * the  1000Base-T Control Register (Address 9).
	 */
	mii_autoneg_adv_reg &= ~REG4_SPEED_MASK;
	mii_1000t_ctrl_reg &= ~REG9_SPEED_MASK;

	DEBUGOUT1("autoneg_advertised %x\n", hw->autoneg_advertised);

	/* Do we want to advertise 10 Mb Half Duplex? */
	if (hw->autoneg_advertised & ADVERTISE_10_HALF) {
		DEBUGOUT("Advertise 10mb Half duplex\n");
		mii_autoneg_adv_reg |= NWAY_AR_10T_HD_CAPS;
	}
	/* Do we want to advertise 10 Mb Full Duplex? */
	if (hw->autoneg_advertised & ADVERTISE_10_FULL) {
		DEBUGOUT("Advertise 10mb Full duplex\n");
		mii_autoneg_adv_reg |= NWAY_AR_10T_FD_CAPS;
	}
	/* Do we want to advertise 100 Mb Half Duplex? */
	if (hw->autoneg_advertised & ADVERTISE_100_HALF) {
		DEBUGOUT("Advertise 100mb Half duplex\n");
		mii_autoneg_adv_reg |= NWAY_AR_100TX_HD_CAPS;
	}
	/* Do we want to advertise 100 Mb Full Duplex? */
	if (hw->autoneg_advertised & ADVERTISE_100_FULL) {
		DEBUGOUT("Advertise 100mb Full duplex\n");
		mii_autoneg_adv_reg |= NWAY_AR_100TX_FD_CAPS;
	}
	/* We do not allow the Phy to advertise 1000 Mb Half Duplex */
	if (hw->autoneg_advertised & ADVERTISE_1000_HALF) {
		DEBUGOUT("Advertise 1000mb Half duplex requested, request"
		    " denied!\n");
	}
	/* Do we want to advertise 1000 Mb Full Duplex? */
	if (hw->autoneg_advertised & ADVERTISE_1000_FULL) {
		DEBUGOUT("Advertise 1000mb Full duplex\n");
		mii_1000t_ctrl_reg |= CR_1000T_FD_CAPS;
		if (hw->phy_type == em_phy_ife) {
			DEBUGOUT("em_phy_ife is a 10/100 PHY. Gigabit speed is"
			    " not supported.\n");
		}
	}
	/*
	 * Check for a software override of the flow control settings, and
	 * setup the PHY advertisement registers accordingly.  If
	 * auto-negotiation is enabled, then software will have to set the
	 * "PAUSE" bits to the correct value in the Auto-Negotiation
	 * Advertisement Register (PHY_AUTONEG_ADV) and re-start
	 * auto-negotiation.
	 *
	 * The possible values of the "fc" parameter are: 0:  Flow control is
	 * completely disabled 1:  Rx flow control is enabled (we can receive
	 * pause frames but not send pause frames). 2:  Tx flow control is
	 * enabled (we can send pause frames but we do not support receiving
	 * pause frames). 3:  Both Rx and TX flow control (symmetric) are
	 * enabled. other:  No software override.  The flow control
	 * configuration in the EEPROM is used.
	 */
	switch (hw->fc) {
	case E1000_FC_NONE:	/* 0 */
		/*
		 * Flow control (RX & TX) is completely disabled by a
		 * software over-ride.
		 */
		mii_autoneg_adv_reg &= ~(NWAY_AR_ASM_DIR | NWAY_AR_PAUSE);
		break;
	case E1000_FC_RX_PAUSE:/* 1 */
		/*
		 * RX Flow control is enabled, and TX Flow control is
		 * disabled, by a software over-ride.
		 */
		/*
		 * Since there really isn't a way to advertise that we are
		 * capable of RX Pause ONLY, we will advertise that we
		 * support both symmetric and asymmetric RX PAUSE.  Later (in
		 * em_config_fc_after_link_up) we will disable the hw's
		 * ability to send PAUSE frames.
		 */
		mii_autoneg_adv_reg |= (NWAY_AR_ASM_DIR | NWAY_AR_PAUSE);
		break;
	case E1000_FC_TX_PAUSE:/* 2 */
		/*
		 * TX Flow control is enabled, and RX Flow control is
		 * disabled, by a software over-ride.
		 */
		mii_autoneg_adv_reg |= NWAY_AR_ASM_DIR;
		mii_autoneg_adv_reg &= ~NWAY_AR_PAUSE;
		break;
	case E1000_FC_FULL:	/* 3 */
		/*
		 * Flow control (both RX and TX) is enabled by a software
		 * over-ride.
		 */
		mii_autoneg_adv_reg |= (NWAY_AR_ASM_DIR | NWAY_AR_PAUSE);
		break;
	default:
		DEBUGOUT("Flow control param set incorrectly\n");
		return -E1000_ERR_CONFIG;
	}

	ret_val = em_write_phy_reg(hw, PHY_AUTONEG_ADV, mii_autoneg_adv_reg);
	if (ret_val)
		return ret_val;

	DEBUGOUT1("Auto-Neg Advertising %x\n", mii_autoneg_adv_reg);

	if (hw->phy_type != em_phy_ife) {
		ret_val = em_write_phy_reg(hw, PHY_1000T_CTRL,
		    mii_1000t_ctrl_reg);
		if (ret_val)
			return ret_val;
	}
	return E1000_SUCCESS;
}

static int32_t
em_phy_force_speed_duplex(struct em_hw *hw)
{
	uint32_t ctrl;
	int32_t  ret_val;
	uint16_t mii_ctrl_reg;
	uint16_t mii_status_reg;
	uint16_t phy_data;
	uint16_t i;
	DEBUGFUNC("em_phy_force_speed_duplex");

	/* Turn off Flow control if we are forcing speed and duplex. */
	hw->fc = E1000_FC_NONE;

	DEBUGOUT1("hw->fc = %d\n", hw->fc);

	/* Read the Device Control Register. */
	ctrl = E1000_READ_REG(hw, CTRL);

	/* Set the bits to Force Speed and Duplex in the Device Ctrl Reg. */
	ctrl |= (E1000_CTRL_FRCSPD | E1000_CTRL_FRCDPX);
	ctrl &= ~(DEVICE_SPEED_MASK);

	/* Clear the Auto Speed Detect Enable bit. */
	ctrl &= ~E1000_CTRL_ASDE;

	/* Read the MII Control Register. */
	ret_val = em_read_phy_reg(hw, PHY_CTRL, &mii_ctrl_reg);
	if (ret_val)
		return ret_val;

	/* We need to disable autoneg in order to force link and duplex. */

	mii_ctrl_reg &= ~MII_CR_AUTO_NEG_EN;

	/* Are we forcing Full or Half Duplex? */
	if (hw->forced_speed_duplex == em_100_full ||
	    hw->forced_speed_duplex == em_10_full) {
		/*
		 * We want to force full duplex so we SET the full duplex
		 * bits in the Device and MII Control Registers.
		 */
		ctrl |= E1000_CTRL_FD;
		mii_ctrl_reg |= MII_CR_FULL_DUPLEX;
		DEBUGOUT("Full Duplex\n");
	} else {
		/*
		 * We want to force half duplex so we CLEAR the full duplex
		 * bits in the Device and MII Control Registers.
		 */
		ctrl &= ~E1000_CTRL_FD;
		mii_ctrl_reg &= ~MII_CR_FULL_DUPLEX;
		DEBUGOUT("Half Duplex\n");
	}

	/* Are we forcing 100Mbps??? */
	if (hw->forced_speed_duplex == em_100_full ||
	    hw->forced_speed_duplex == em_100_half) {
		/* Set the 100Mb bit and turn off the 1000Mb and 10Mb bits. */
		ctrl |= E1000_CTRL_SPD_100;
		mii_ctrl_reg |= MII_CR_SPEED_100;
		mii_ctrl_reg &= ~(MII_CR_SPEED_1000 | MII_CR_SPEED_10);
		DEBUGOUT("Forcing 100mb ");
	} else {
		/* Set the 10Mb bit and turn off the 1000Mb and 100Mb bits. */
		ctrl &= ~(E1000_CTRL_SPD_1000 | E1000_CTRL_SPD_100);
		mii_ctrl_reg |= MII_CR_SPEED_10;
		mii_ctrl_reg &= ~(MII_CR_SPEED_1000 | MII_CR_SPEED_100);
		DEBUGOUT("Forcing 10mb ");
	}

	em_config_collision_dist(hw);

	/* Write the configured values back to the Device Control Reg. */
	E1000_WRITE_REG(hw, CTRL, ctrl);

	if ((hw->phy_type == em_phy_m88) ||
	    (hw->phy_type == em_phy_gg82563) ||
	    (hw->phy_type == em_phy_bm) ||
	    (hw->phy_type == em_phy_oem ||
	    (hw->phy_type == em_phy_82578))) {
		ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;
		/*
		 * Clear Auto-Crossover to force MDI manually. M88E1000
		 * requires MDI forced whenever speed are duplex are forced.
		 */
		phy_data &= ~M88E1000_PSCR_AUTO_X_MODE;
		ret_val = em_write_phy_reg(hw, M88E1000_PHY_SPEC_CTRL,
		    phy_data);
		if (ret_val)
			return ret_val;

		DEBUGOUT1("M88E1000 PSCR: %x \n", phy_data);

		/* Need to reset the PHY or these changes will be ignored */
		mii_ctrl_reg |= MII_CR_RESET;

	}
	else if (hw->phy_type == em_phy_rtl8211) {
		ret_val = em_read_phy_reg_ex(hw, RGEPHY_CR, &phy_data);
		if(ret_val) {
			printf("Unable to read RGEPHY_CR register\n"
			    );
			return ret_val;
		}

		/*
		 * Clear Auto-Crossover to force MDI manually. RTL8211 requires
		 * MDI forced whenever speed are duplex are forced.
		 */

		phy_data |= RGEPHY_CR_MDI_MASK;  // enable MDIX
		ret_val = em_write_phy_reg_ex(hw, RGEPHY_CR, phy_data);
		if(ret_val) {
			printf("Unable to write RGEPHY_CR register\n");
			return ret_val;
		}
		mii_ctrl_reg |= MII_CR_RESET;

	}
	/* Disable MDI-X support for 10/100 */
	else if (hw->phy_type == em_phy_ife) {
		ret_val = em_read_phy_reg(hw, IFE_PHY_MDIX_CONTROL, &phy_data);
		if (ret_val)
			return ret_val;

		phy_data &= ~IFE_PMC_AUTO_MDIX;
		phy_data &= ~IFE_PMC_FORCE_MDIX;

		ret_val = em_write_phy_reg(hw, IFE_PHY_MDIX_CONTROL, phy_data);
		if (ret_val)
			return ret_val;
	} else {
		/*
		 * Clear Auto-Crossover to force MDI manually.  IGP requires
		 * MDI forced whenever speed or duplex are forced.
		 */
		ret_val = em_read_phy_reg(hw, IGP01E1000_PHY_PORT_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data &= ~IGP01E1000_PSCR_AUTO_MDIX;
		phy_data &= ~IGP01E1000_PSCR_FORCE_MDI_MDIX;

		ret_val = em_write_phy_reg(hw, IGP01E1000_PHY_PORT_CTRL,
		    phy_data);
		if (ret_val)
			return ret_val;
	}

	/* Write back the modified PHY MII control register. */
	ret_val = em_write_phy_reg(hw, PHY_CTRL, mii_ctrl_reg);
	if (ret_val)
		return ret_val;

	usec_delay(1);
	/*
	 * The wait_autoneg_complete flag may be a little misleading here.
	 * Since we are forcing speed and duplex, Auto-Neg is not enabled.
	 * But we do want to delay for a period while forcing only so we
	 * don't generate false No Link messages.  So we will wait here only
	 * if the user has set wait_autoneg_complete to 1, which is the
	 * default.
	 */
	if (hw->wait_autoneg_complete) {
		/* We will wait for autoneg to complete. */
		DEBUGOUT("Waiting for forced speed/duplex link.\n");
		mii_status_reg = 0;
		/*
		 * We will wait for autoneg to complete or 4.5 seconds to
		 * expire.
		 */
		for (i = PHY_FORCE_TIME; i > 0; i--) {
			/*
			 * Read the MII Status Register and wait for Auto-Neg
			 * Complete bit to be set.
			 */
			ret_val = em_read_phy_reg(hw, PHY_STATUS,
			    &mii_status_reg);
			if (ret_val)
				return ret_val;

			ret_val = em_read_phy_reg(hw, PHY_STATUS,
			    &mii_status_reg);
			if (ret_val)
				return ret_val;

			if (mii_status_reg & MII_SR_LINK_STATUS)
				break;
			msec_delay(100);
		}
		if ((i == 0) &&
		    ((hw->phy_type == em_phy_m88) ||
		    (hw->phy_type == em_phy_gg82563) ||
		    (hw->phy_type == em_phy_bm))) {
			/*
			 * We didn't get link.  Reset the DSP and wait again
			 * for link.
			 */
			ret_val = em_phy_reset_dsp(hw);
			if (ret_val) {
				DEBUGOUT("Error Resetting PHY DSP\n");
				return ret_val;
			}
		}
		/*
		 * This loop will early-out if the link condition has been
		 * met.
		 */
		for (i = PHY_FORCE_TIME; i > 0; i--) {
			if (mii_status_reg & MII_SR_LINK_STATUS)
				break;
			msec_delay(100);
			/*
			 * Read the MII Status Register and wait for Auto-Neg
			 * Complete bit to be set.
			 */
			ret_val = em_read_phy_reg(hw, PHY_STATUS,
			    &mii_status_reg);
			if (ret_val)
				return ret_val;

			ret_val = em_read_phy_reg(hw, PHY_STATUS,
			    &mii_status_reg);
			if (ret_val)
				return ret_val;
		}
	}
	if (hw->phy_type == em_phy_m88 ||
	    hw->phy_type == em_phy_bm ||
	    hw->phy_type == em_phy_oem) {
		/*
		 * Because we reset the PHY above, we need to re-force TX_CLK
		 * in the Extended PHY Specific Control Register to 25MHz
		 * clock.  This value defaults back to a 2.5MHz clock when
		 * the PHY is reset.
		 */
		ret_val = em_read_phy_reg(hw, M88E1000_EXT_PHY_SPEC_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data |= M88E1000_EPSCR_TX_CLK_25;
		ret_val = em_write_phy_reg(hw, M88E1000_EXT_PHY_SPEC_CTRL,
		    phy_data);
		if (ret_val)
			return ret_val;
		/*
		 * In addition, because of the s/w reset above, we need to
		 * enable CRS on TX.  This must be set for both full and half
		 * duplex operation.
		 */
		ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;

		if (hw->phy_id == M88E1141_E_PHY_ID)
			phy_data &= ~M88E1000_PSCR_ASSERT_CRS_ON_TX;
		else
			phy_data |= M88E1000_PSCR_ASSERT_CRS_ON_TX;

		ret_val = em_write_phy_reg(hw, M88E1000_PHY_SPEC_CTRL,
		    phy_data);
		if (ret_val)
			return ret_val;

		if ((hw->mac_type == em_82544 || hw->mac_type == em_82543) &&
		    (!hw->autoneg) && (hw->forced_speed_duplex == em_10_full ||
		    hw->forced_speed_duplex == em_10_half)) {
			ret_val = em_polarity_reversal_workaround(hw);
			if (ret_val)
				return ret_val;
		}
	} else if (hw->phy_type == em_phy_rtl8211) {
		/*
		* In addition, because of the s/w reset above, we need to enable
		* CRX on TX.  This must be set for both full and half duplex
		* operation.
		*/

		ret_val = em_read_phy_reg_ex(hw, RGEPHY_CR, &phy_data);
		if(ret_val) {
			printf("Unable to read RGEPHY_CR register\n");
			return ret_val;
		}

		phy_data &= ~RGEPHY_CR_ASSERT_CRS;
		ret_val = em_write_phy_reg_ex(hw, RGEPHY_CR, phy_data);
		if(ret_val) {
			printf("Unable to write RGEPHY_CR register\n");
			return ret_val;
		}
	} else if (hw->phy_type == em_phy_gg82563) {
		/*
		 * The TX_CLK of the Extended PHY Specific Control Register
		 * defaults to 2.5MHz on a reset.  We need to re-force it
		 * back to 25MHz, if we're not in a forced 10/duplex
		 * configuration.
		 */
		ret_val = em_read_phy_reg(hw, GG82563_PHY_MAC_SPEC_CTRL,
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data &= ~GG82563_MSCR_TX_CLK_MASK;
		if ((hw->forced_speed_duplex == em_10_full) ||
		    (hw->forced_speed_duplex == em_10_half))
			phy_data |= GG82563_MSCR_TX_CLK_10MBPS_2_5MHZ;
		else
			phy_data |= GG82563_MSCR_TX_CLK_100MBPS_25MHZ;

		/* Also due to the reset, we need to enable CRS on Tx. */
		phy_data |= GG82563_MSCR_ASSERT_CRS_ON_TX;

		ret_val = em_write_phy_reg(hw, GG82563_PHY_MAC_SPEC_CTRL,
		    phy_data);
		if (ret_val)
			return ret_val;
	}
	return E1000_SUCCESS;
}

static void
em_config_collision_dist(struct em_hw *hw)
{
	uint32_t tctl, coll_dist;
	DEBUGFUNC("em_config_collision_dist");

	if (hw->mac_type < em_82543)
		coll_dist = E1000_COLLISION_DISTANCE_82542;
	else
		coll_dist = E1000_COLLISION_DISTANCE;

	tctl = E1000_READ_REG(hw, TCTL);

	tctl &= ~E1000_TCTL_COLD;
	tctl |= coll_dist << E1000_COLD_SHIFT;

	E1000_WRITE_REG(hw, TCTL, tctl);
	E1000_WRITE_FLUSH(hw);
}

static int32_t
em_config_mac_to_phy(struct em_hw *hw)
{
	uint32_t ctrl;
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_config_mac_to_phy");
	/*
	 * 82544 or newer MAC, Auto Speed Detection takes care of MAC
	 * speed/duplex configuration.
	 */
	if (hw->mac_type >= em_82544
	    && hw->mac_type != em_icp_xxxx)
		return E1000_SUCCESS;
	/*
	 * Read the Device Control Register and set the bits to Force Speed
	 * and Duplex.
	 */
	ctrl = E1000_READ_REG(hw, CTRL);
	ctrl |= (E1000_CTRL_FRCSPD | E1000_CTRL_FRCDPX);
	ctrl &= ~(E1000_CTRL_SPD_SEL | E1000_CTRL_ILOS);
	/*
	 * Set up duplex in the Device Control and Transmit Control registers
	 * depending on negotiated values.
	 */
	ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_STATUS, &phy_data);
	if (ret_val)
		return ret_val;

	if (phy_data & M88E1000_PSSR_DPLX)
		ctrl |= E1000_CTRL_FD;
	else
		ctrl &= ~E1000_CTRL_FD;

	em_config_collision_dist(hw);
	/*
	 * Set up speed in the Device Control register depending on
	 * negotiated values.
	 */
	if ((phy_data & M88E1000_PSSR_SPEED) == M88E1000_PSSR_1000MBS)
		ctrl |= E1000_CTRL_SPD_1000;
	else if ((phy_data & M88E1000_PSSR_SPEED) == M88E1000_PSSR_100MBS)
		ctrl |= E1000_CTRL_SPD_100;

	/* Write the configured values back to the Device Control Reg. */
	E1000_WRITE_REG(hw, CTRL, ctrl);
	return E1000_SUCCESS;
}

static int32_t
em_force_mac_fc(struct em_hw *hw)
{
	uint32_t ctrl;
	DEBUGFUNC("em_force_mac_fc");

	/* Get the current configuration of the Device Control Register */
	ctrl = E1000_READ_REG(hw, CTRL);
	/*
	 * Because we didn't get link via the internal auto-negotiation
	 * mechanism (we either forced link or we got link via PHY auto-neg),
	 * we have to manually enable/disable transmit an receive flow
	 * control.
	 *
	 * The "Case" statement below enables/disable flow control according to
	 * the "hw->fc" parameter.
	 *
	 * The possible values of the "fc" parameter are: 0:  Flow control is
	 * completely disabled 1:  Rx flow control is enabled (we can receive
	 * pause frames but not send pause frames). 2:  Tx flow control is
	 * enabled (we can send pause frames but we do not receive
	 * pause frames). 3:  Both Rx and TX flow control (symmetric) is
	 * enabled. other:  No other values should be possible at this point.
	 */

	switch (hw->fc) {
	case E1000_FC_NONE:
		ctrl &= (~(E1000_CTRL_TFCE | E1000_CTRL_RFCE));
		break;
	case E1000_FC_RX_PAUSE:
		ctrl &= (~E1000_CTRL_TFCE);
		ctrl |= E1000_CTRL_RFCE;
		break;
	case E1000_FC_TX_PAUSE:
		ctrl &= (~E1000_CTRL_RFCE);
		ctrl |= E1000_CTRL_TFCE;
		break;
	case E1000_FC_FULL:
		ctrl |= (E1000_CTRL_TFCE | E1000_CTRL_RFCE);
		break;
	default:
		DEBUGOUT("Flow control param set incorrectly\n");
		return -E1000_ERR_CONFIG;
	}

	/* Disable TX Flow Control for 82542 (rev 2.0) */
	if (hw->mac_type == em_82542_rev2_0)
		ctrl &= (~E1000_CTRL_TFCE);

	E1000_WRITE_REG(hw, CTRL, ctrl);
	return E1000_SUCCESS;
}

static int32_t
em_config_fc_after_link_up(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t mii_status_reg;
	uint16_t mii_nway_adv_reg;
	uint16_t mii_nway_lp_ability_reg;
	uint16_t speed;
	uint16_t duplex;
	DEBUGFUNC("em_config_fc_after_link_up");
	/*
	 * Check for the case where we have fiber media and auto-neg failed
	 * so we had to force link.  In this case, we need to force the
	 * configuration of the MAC to match the "fc" parameter.
	 */
	if (((hw->media_type == em_media_type_fiber) && (hw->autoneg_failed))
	    || ((hw->media_type == em_media_type_internal_serdes) &&
	    (hw->autoneg_failed)) ||
	    ((hw->media_type == em_media_type_copper) && (!hw->autoneg)) ||
	    ((hw->media_type == em_media_type_oem) && (!hw->autoneg))) {
		ret_val = em_force_mac_fc(hw);
		if (ret_val) {
			DEBUGOUT("Error forcing flow control settings\n");
			return ret_val;
		}
	}
	/*
	 * Check for the case where we have copper media and auto-neg is
	 * enabled.  In this case, we need to check and see if Auto-Neg has
	 * completed, and if so, how the PHY and link partner has flow
	 * control configured.
	 */
	if ((hw->media_type == em_media_type_copper ||
	    (hw->media_type == em_media_type_oem)) &&
	    hw->autoneg) {
		/*
		 * Read the MII Status Register and check to see if AutoNeg
		 * has completed.  We read this twice because this reg has
		 * some "sticky" (latched) bits.
		 */
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &mii_status_reg);
		if (ret_val)
			return ret_val;
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &mii_status_reg);
		if (ret_val)
			return ret_val;

		if (mii_status_reg & MII_SR_AUTONEG_COMPLETE) {
			/*
			 * The AutoNeg process has completed, so we now need
			 * to read both the Auto Negotiation Advertisement
			 * Register (Address 4) and the Auto_Negotiation Base
			 * Page Ability Register (Address 5) to determine how
			 * flow control was negotiated.
			 */
			ret_val = em_read_phy_reg(hw, PHY_AUTONEG_ADV,
			    &mii_nway_adv_reg);
			if (ret_val)
				return ret_val;
			ret_val = em_read_phy_reg(hw, PHY_LP_ABILITY,
			    &mii_nway_lp_ability_reg);
			if (ret_val)
				return ret_val;
			/*
			 * Two bits in the Auto Negotiation Advertisement
			 * Register (Address 4) and two bits in the Auto
			 * Negotiation Base Page Ability Register (Address 5)
			 * determine flow control for both the PHY and the
			 * link partner.  The following table, taken out of
			 * the IEEE 802.3ab/D6.0 dated March 25, 1999,
			 * describes these PAUSE resolution bits and how flow
			 * control is determined based upon these settings.
			 * NOTE:  DC = Don't Care
			 *
			 *   LOCAL DEVICE   |   LINK PARTNER  |
			 *  PAUSE | ASM_DIR | PAUSE | ASM_DIR | NIC Resolution
			 * -------|---------|-------|---------|---------------
			 *    0   |    0    |  DC   |   DC    | em_fc_none
 			 *    0   |    1    |   0   |   DC    | em_fc_none
			 *    0   |    1    |   1   |    0    | em_fc_none
			 *    0   |    1    |   1   |    1    | em_fc_tx_pause
			 *    1   |    0    |   0   |   DC    | em_fc_none
			 *    1   |   DC    |   1   |   DC    | em_fc_full
			 *    1   |    1    |   0   |    0    | em_fc_none
			 *    1   |    1    |   0   |    1    | em_fc_rx_pause
			 *
			 */
			/*
			 * Are both PAUSE bits set to 1?  If so, this implies
			 * Symmetric Flow Control is enabled at both ends.
			 * The ASM_DIR bits are irrelevant per the spec.
			 *
			 * For Symmetric Flow Control:
			 *
			 *   LOCAL DEVICE  |   LINK PARTNER
			 * PAUSE | ASM_DIR | PAUSE | ASM_DIR | Result
			 * -------|---------|-------|---------|---------------
			 *    1   |   DC    |   1   |   DC    | em_fc_full
			 *
			 */
			if ((mii_nway_adv_reg & NWAY_AR_PAUSE) &&
			    (mii_nway_lp_ability_reg & NWAY_LPAR_PAUSE)) {
				/*
				 * Now we need to check if the user selected
				 * RX ONLY of pause frames.  In this case, we
				 * had to advertise FULL flow control because
				 * we could not advertise RX ONLY. Hence, we
				 * must now check to see if we need to turn
				 * OFF  the TRANSMISSION of PAUSE frames.
				 */
				if (hw->original_fc == E1000_FC_FULL) {
					hw->fc = E1000_FC_FULL;
					DEBUGOUT("Flow Control = FULL.\n");
				} else {
					hw->fc = E1000_FC_RX_PAUSE;
					DEBUGOUT("Flow Control = RX PAUSE"
					    " frames only.\n");
				}
			}
			/*
			 * For receiving PAUSE frames ONLY.
			 *
			 * LOCAL DEVICE  |   LINK PARTNER PAUSE | ASM_DIR |
			 * PAUSE | ASM_DIR | Result
			 * -------|---------|-------|---------|---------------
			 * ----- 0   |    1    |   1   |    1    |
			 * em_fc_tx_pause
			 *
			 */
			else if (!(mii_nway_adv_reg & NWAY_AR_PAUSE) &&
			    (mii_nway_adv_reg & NWAY_AR_ASM_DIR) &&
			    (mii_nway_lp_ability_reg & NWAY_LPAR_PAUSE) &&
			    (mii_nway_lp_ability_reg & NWAY_LPAR_ASM_DIR)) {
				hw->fc = E1000_FC_TX_PAUSE;
				DEBUGOUT("Flow Control = TX PAUSE frames only."
				    "\n");
			}
			/*
			 * For transmitting PAUSE frames ONLY.
			 *
			 *    LOCAL DEVICE  |   LINK PARTNER
			 *  PAUSE | ASM_DIR | PAUSE | ASM_DIR | Result
			 * -------|---------|-------|---------|---------------
			 *    1   |    1    |   0   |    1    | em_fc_rx_pause
			 *
			 */
			else if ((mii_nway_adv_reg & NWAY_AR_PAUSE) &&
			    (mii_nway_adv_reg & NWAY_AR_ASM_DIR) &&
			    !(mii_nway_lp_ability_reg & NWAY_LPAR_PAUSE) &&
			    (mii_nway_lp_ability_reg & NWAY_LPAR_ASM_DIR)) {
				hw->fc = E1000_FC_RX_PAUSE;
				DEBUGOUT("Flow Control = RX PAUSE frames only."
				    "\n");
			}
			/*
			 * Per the IEEE spec, at this point flow control
			 * should be disabled.  However, we want to consider
			 * that we could be connected to a legacy switch that
			 * doesn't advertise desired flow control, but can be
			 * forced on the link partner.  So if we advertised
			 * no flow control, that is what we will resolve to.
			 * If we advertised some kind of receive capability
			 * (Rx Pause Only or Full Flow Control) and the link
			 * partner advertised none, we will configure
			 * ourselves to enable Rx Flow Control only.  We can
			 * do this safely for two reasons:  If the link
			 * partner really didn't want flow control enabled,
			 * and we enable Rx, no harm done since we won't be
			 * receiving any PAUSE frames anyway.  If the intent
			 * on the link partner was to have flow control
			 * enabled, then by us enabling RX only, we can at
			 * least receive pause frames and process them. This
			 * is a good idea because in most cases, since we are
			 * predominantly a server NIC, more times than not we
			 * will be asked to delay transmission of packets
			 * than asking our link partner to pause transmission
			 * of frames.
			 */
			else if ((hw->original_fc == E1000_FC_NONE ||
			    hw->original_fc == E1000_FC_TX_PAUSE) ||
			    hw->fc_strict_ieee) {
				hw->fc = E1000_FC_NONE;
				DEBUGOUT("Flow Control = NONE.\n");
			} else {
				hw->fc = E1000_FC_RX_PAUSE;
				DEBUGOUT("Flow Control = RX PAUSE frames only."
				    "\n");
			}
			/*
			 * Now we need to do one last check...  If we auto-
			 * negotiated to HALF DUPLEX, flow control should not
			 * be enabled per IEEE 802.3 spec.
			 */
			ret_val = em_get_speed_and_duplex(hw, &speed, &duplex);
			if (ret_val) {
				DEBUGOUT("Error getting link speed and duplex"
				    "\n");
				return ret_val;
			}
			if (duplex == HALF_DUPLEX)
				hw->fc = E1000_FC_NONE;
			/*
			 * Now we call a subroutine to actually force the MAC
			 * controller to use the correct flow control
			 * settings.
			 */
			ret_val = em_force_mac_fc(hw);
			if (ret_val) {
				DEBUGOUT("Error forcing flow control settings"
				    "\n");
				return ret_val;
			}
		} else {
			DEBUGOUT("Copper PHY and Auto Neg has not completed."
			    "\n");
		}
	}
	return E1000_SUCCESS;
}

static int32_t
em_check_for_link(struct em_hw *hw)
{
	uint32_t rxcw = 0;
	uint32_t ctrl;
	uint32_t status;
	uint32_t rctl;
	uint32_t icr;
	uint32_t signal = 0;
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_check_for_link");
	uint16_t speed, duplex;

	if (hw->mac_type >= em_82575 &&
	    hw->media_type != em_media_type_copper) {
		ret_val = em_get_pcs_speed_and_duplex_82575(hw, &speed,
		    &duplex);
		hw->get_link_status = hw->serdes_link_down;

		return (ret_val);
	}

	ctrl = E1000_READ_REG(hw, CTRL);
	status = E1000_READ_REG(hw, STATUS);
	/*
	 * On adapters with a MAC newer than 82544, SW Definable pin 1 will
	 * be set when the optics detect a signal. On older adapters, it will
	 * be cleared when there is a signal.  This applies to fiber media
	 * only.
	 */
	if ((hw->media_type == em_media_type_fiber) ||
	    (hw->media_type == em_media_type_internal_serdes)) {
		rxcw = E1000_READ_REG(hw, RXCW);

		if (hw->media_type == em_media_type_fiber) {
			signal = (hw->mac_type > em_82544) ? 
			    E1000_CTRL_SWDPIN1 : 0;
			if (status & E1000_STATUS_LU)
				hw->get_link_status = FALSE;
		}
	}
	/*
	 * If we have a copper PHY then we only want to go out to the PHY
	 * registers to see if Auto-Neg has completed and/or if our link
	 * status has changed.  The get_link_status flag will be set if we
	 * receive a Link Status Change interrupt or we have Rx Sequence
	 * Errors.
	 */
	if ((hw->media_type == em_media_type_copper ||
	    (hw->media_type == em_media_type_oem)) &&
	    hw->get_link_status) {
		/*
		 * First we want to see if the MII Status Register reports
		 * link.  If so, then we want to get the current speed/duplex
		 * of the PHY. Read the register twice since the link bit is
		 * sticky.
		 */
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);
		if (ret_val)
			return ret_val;
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);
		if (ret_val)
			return ret_val;

		hw->icp_xxxx_is_link_up = (phy_data & MII_SR_LINK_STATUS) != 0;

		if (hw->mac_type == em_pchlan) {
			ret_val = em_k1_gig_workaround_hv(hw,
			    hw->icp_xxxx_is_link_up);
			if (ret_val)
				return ret_val;
		}

		if (phy_data & MII_SR_LINK_STATUS) {
			hw->get_link_status = FALSE;

			if (hw->phy_type == em_phy_82578) {
				ret_val = em_link_stall_workaround_hv(hw);
				if (ret_val)
					return ret_val;
			}

			if (hw->mac_type == em_pch2lan) {
				ret_val = em_k1_workaround_lv(hw);
				if (ret_val)
					return ret_val;
			}
			/* Work-around I218 hang issue */
			if ((hw->device_id == E1000_DEV_ID_PCH_LPTLP_I218_LM) ||
			    (hw->device_id == E1000_DEV_ID_PCH_LPTLP_I218_V) ||
			    (hw->device_id == E1000_DEV_ID_PCH_I218_LM3) ||
			    (hw->device_id == E1000_DEV_ID_PCH_I218_V3)) {
				ret_val = em_k1_workaround_lpt_lp(hw,
				    hw->icp_xxxx_is_link_up);
				if (ret_val)
					return ret_val;
			}

			/*
			 * Check if there was DownShift, must be checked
			 * immediately after link-up
			 */
			em_check_downshift(hw);

			/* Enable/Disable EEE after link up */
			if (hw->mac_type >= em_pch2lan) {
				ret_val = em_set_eee_pchlan(hw);
				if (ret_val)
					return ret_val;
			}

			/*
			 * If we are on 82544 or 82543 silicon and
			 * speed/duplex are forced to 10H or 10F, then we
			 * will implement the polarity reversal workaround.
			 * We disable interrupts first, and upon returning,
			 * place the devices interrupt state to its previous
			 * value except for the link status change interrupt
			 * which will happen due to the execution of this
			 * workaround.
			 */
			if ((hw->mac_type == em_82544 ||
			    hw->mac_type == em_82543) && (!hw->autoneg) &&
			    (hw->forced_speed_duplex == em_10_full ||
			    hw->forced_speed_duplex == em_10_half)) {
				E1000_WRITE_REG(hw, IMC, 0xffffffff);
				ret_val = em_polarity_reversal_workaround(hw);
				icr = E1000_READ_REG(hw, ICR);
				E1000_WRITE_REG(hw, ICS, 
				    (icr & ~E1000_ICS_LSC));
				E1000_WRITE_REG(hw, IMS, IMS_ENABLE_MASK);
			}
		} else {
			/* No link detected */
			em_config_dsp_after_link_change(hw, FALSE);
			return 0;
		}
		/*
		 * If we are forcing speed/duplex, then we simply return
		 * since we have already determined whether we have link or
		 * not.
		 */
		if (!hw->autoneg)
			return -E1000_ERR_CONFIG;

		/* optimize the dsp settings for the igp phy */
		em_config_dsp_after_link_change(hw, TRUE);
		/*
		 * We have a M88E1000 PHY and Auto-Neg is enabled.  If we
		 * have Si on board that is 82544 or newer, Auto Speed
		 * Detection takes care of MAC speed/duplex configuration.
		 * So we only need to configure Collision Distance in the
		 * MAC.  Otherwise, we need to force speed/duplex on the MAC
		 * to the current PHY speed/duplex settings.
		 */
		if (hw->mac_type >= em_82544 && hw->mac_type != em_icp_xxxx) {
			em_config_collision_dist(hw);
		} else {
			ret_val = em_config_mac_to_phy(hw);
			if (ret_val) {
				DEBUGOUT("Error configuring MAC to PHY"
				    " settings\n");
				return ret_val;
			}
		}
		/*
		 * Configure Flow Control now that Auto-Neg has completed.
		 * First, we need to restore the desired flow control
		 * settings because we may have had to re-autoneg with a
		 * different link partner.
		 */
		ret_val = em_config_fc_after_link_up(hw);
		if (ret_val) {
			DEBUGOUT("Error configuring flow control\n");
			return ret_val;
		}
		/*
		 * At this point we know that we are on copper and we have
		 * auto-negotiated link.  These are conditions for checking
		 * the link partner capability register.  We use the link
		 * speed to determine if TBI compatibility needs to be turned
		 * on or off.  If the link is not at gigabit speed, then TBI
		 * compatibility is not needed.  If we are at gigabit speed,
		 * we turn on TBI compatibility.
		 */
		if (hw->tbi_compatibility_en) {
			uint16_t speed, duplex;
			ret_val = em_get_speed_and_duplex(hw, &speed, &duplex);
			if (ret_val) {
				DEBUGOUT("Error getting link speed and duplex"
				    "\n");
				return ret_val;
			}
			if (speed != SPEED_1000) {
				/*
				 * If link speed is not set to gigabit speed,
				 * we do not need to enable TBI
				 * compatibility.
				 */
				if (hw->tbi_compatibility_on) {
					/*
					 * If we previously were in the mode,
					 * turn it off.
					 */
					rctl = E1000_READ_REG(hw, RCTL);
					rctl &= ~E1000_RCTL_SBP;
					E1000_WRITE_REG(hw, RCTL, rctl);
					hw->tbi_compatibility_on = FALSE;
				}
			} else {
				/*
				 * If TBI compatibility is was previously
				 * off, turn it on. For compatibility with a
				 * TBI link partner, we will store bad
				 * packets. Some frames have an additional
				 * byte on the end and will look like CRC
				 * errors to the hardware.
				 */
				if (!hw->tbi_compatibility_on) {
					hw->tbi_compatibility_on = TRUE;
					rctl = E1000_READ_REG(hw, RCTL);
					rctl |= E1000_RCTL_SBP;
					E1000_WRITE_REG(hw, RCTL, rctl);
				}
			}
		}
	}
	/*
	 * If we don't have link (auto-negotiation failed or link partner
	 * cannot auto-negotiate), the cable is plugged in (we have signal),
	 * and our link partner is not trying to auto-negotiate with us (we
	 * are receiving idles or data), we need to force link up. We also
	 * need to give auto-negotiation time to complete, in case the cable
	 * was just plugged in. The autoneg_failed flag does this.
	 */
	else if ((((hw->media_type == em_media_type_fiber) &&
	    ((ctrl & E1000_CTRL_SWDPIN1) == signal)) ||
	    (hw->media_type == em_media_type_internal_serdes)) &&
	    (!(status & E1000_STATUS_LU)) && (!(rxcw & E1000_RXCW_C))) {
		if (hw->autoneg_failed == 0) {
			hw->autoneg_failed = 1;
			return 0;
		}
		DEBUGOUT("NOT RXing /C/, disable AutoNeg and force link.\n");

		/* Disable auto-negotiation in the TXCW register */
		E1000_WRITE_REG(hw, TXCW, (hw->txcw & ~E1000_TXCW_ANE));

		/* Force link-up and also force full-duplex. */
		ctrl = E1000_READ_REG(hw, CTRL);
		ctrl |= (E1000_CTRL_SLU | E1000_CTRL_FD);
		E1000_WRITE_REG(hw, CTRL, ctrl);

		/* Configure Flow Control after forcing link up. */
		ret_val = em_config_fc_after_link_up(hw);
		if (ret_val) {
			DEBUGOUT("Error configuring flow control\n");
			return ret_val;
		}
	}
	/*
	 * If we are forcing link and we are receiving /C/ ordered sets,
	 * re-enable auto-negotiation in the TXCW register and disable forced
	 * link in the Device Control register in an attempt to
	 * auto-negotiate with our link partner.
	 */
	else if (((hw->media_type == em_media_type_fiber) ||
	    (hw->media_type == em_media_type_internal_serdes)) &&
	    (ctrl & E1000_CTRL_SLU) && (rxcw & E1000_RXCW_C)) {
		DEBUGOUT("RXing /C/, enable AutoNeg and stop forcing link.\n");
		E1000_WRITE_REG(hw, TXCW, hw->txcw);
		E1000_WRITE_REG(hw, CTRL, (ctrl & ~E1000_CTRL_SLU));

		hw->serdes_link_down = FALSE;
	}
	/*
	 * If we force link for non-auto-negotiation switch, check link
	 * status based on MAC synchronization for internal serdes media
	 * type.
	 */
	else if ((hw->media_type == em_media_type_internal_serdes) &&
	    !(E1000_TXCW_ANE & E1000_READ_REG(hw, TXCW))) {
		/* SYNCH bit and IV bit are sticky. */
		usec_delay(10);
		if (E1000_RXCW_SYNCH & E1000_READ_REG(hw, RXCW)) {
			if (!(rxcw & E1000_RXCW_IV)) {
				hw->serdes_link_down = FALSE;
				DEBUGOUT("SERDES: Link is up.\n");
			}
		} else {
			hw->serdes_link_down = TRUE;
			DEBUGOUT("SERDES: Link is down.\n");
		}
	}
	if ((hw->media_type == em_media_type_internal_serdes) &&
	    (E1000_TXCW_ANE & E1000_READ_REG(hw, TXCW))) {
		hw->serdes_link_down = !(E1000_STATUS_LU & 
		    E1000_READ_REG(hw, STATUS));
	}
	return E1000_SUCCESS;
}

static int32_t
em_get_pcs_speed_and_duplex_82575(struct em_hw *hw, uint16_t *speed,
    uint16_t *duplex)
{
	uint32_t pcs;

	hw->serdes_link_down = TRUE;
	*speed = 0;
	*duplex = 0;

	/*
	 * Read the PCS Status register for link state. For non-copper mode,
	 * the status register is not accurate. The PCS status register is
	 * used instead.
	 */
	pcs = E1000_READ_REG(hw, PCS_LSTAT);

	/*
	 * The link up bit determines when link is up on autoneg. The sync ok
	 * gets set once both sides sync up and agree upon link. Stable link
	 * can be determined by checking for both link up and link sync ok
	 */
	if ((pcs & E1000_PCS_LSTS_LINK_OK) && (pcs & E1000_PCS_LSTS_SYNK_OK)) {
		hw->serdes_link_down = FALSE;
	
		/* Detect and store PCS speed */
		if (pcs & E1000_PCS_LSTS_SPEED_1000) {
			*speed = SPEED_1000;
		} else if (pcs & E1000_PCS_LSTS_SPEED_100) {
			*speed = SPEED_100;
		} else {
			*speed = SPEED_10;
		}

		/* Detect and store PCS duplex */
		if (pcs & E1000_PCS_LSTS_DUPLEX_FULL) {
			*duplex = FULL_DUPLEX;
		} else {
			*duplex = HALF_DUPLEX;
		}
	}

	return (0);
}

static int32_t
em_get_speed_and_duplex(struct em_hw *hw, uint16_t *speed, uint16_t *duplex)
{
	uint32_t status;
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_get_speed_and_duplex");

	if (hw->mac_type >= em_82575 && hw->media_type != em_media_type_copper)
		return em_get_pcs_speed_and_duplex_82575(hw, speed, duplex);

	if (hw->mac_type >= em_82543) {
		status = E1000_READ_REG(hw, STATUS);
		if (status & E1000_STATUS_SPEED_1000) {
			*speed = SPEED_1000;
			DEBUGOUT("1000 Mbs, ");
		} else if (status & E1000_STATUS_SPEED_100) {
			*speed = SPEED_100;
			DEBUGOUT("100 Mbs, ");
		} else {
			*speed = SPEED_10;
			DEBUGOUT("10 Mbs, ");
		}

		if (status & E1000_STATUS_FD) {
			*duplex = FULL_DUPLEX;
			DEBUGOUT("Full Duplex\n");
		} else {
			*duplex = HALF_DUPLEX;
			DEBUGOUT(" Half Duplex\n");
		}
	} else {
		DEBUGOUT("1000 Mbs, Full Duplex\n");
		*speed = SPEED_1000;
		*duplex = FULL_DUPLEX;
	}
	/*
	 * IGP01 PHY may advertise full duplex operation after speed
	 * downgrade even if it is operating at half duplex.  Here we set the
	 * duplex settings to match the duplex in the link partner's
	 * capabilities.
	 */
	if (hw->phy_type == em_phy_igp && hw->speed_downgraded) {
		ret_val = em_read_phy_reg(hw, PHY_AUTONEG_EXP, &phy_data);
		if (ret_val)
			return ret_val;

		if (!(phy_data & NWAY_ER_LP_NWAY_CAPS))
			*duplex = HALF_DUPLEX;
		else {
			ret_val = em_read_phy_reg(hw, PHY_LP_ABILITY,
			    &phy_data);
			if (ret_val)
				return ret_val;
			if ((*speed == SPEED_100 && 
			    !(phy_data & NWAY_LPAR_100TX_FD_CAPS)) ||
			    (*speed == SPEED_10 && 
			    !(phy_data & NWAY_LPAR_10T_FD_CAPS)))
				*duplex = HALF_DUPLEX;
		}
	}
	if ((hw->mac_type == em_80003es2lan) &&
	    (hw->media_type == em_media_type_copper)) {
		if (*speed == SPEED_1000)
			ret_val = em_configure_kmrn_for_1000(hw);
		else
			ret_val = em_configure_kmrn_for_10_100(hw, *duplex);
		if (ret_val)
			return ret_val;
	}
	if ((hw->mac_type == em_ich8lan) &&
	    (hw->phy_type == em_phy_igp_3) &&
	    (*speed == SPEED_1000)) {
		ret_val = em_kumeran_lock_loss_workaround(hw);
		if (ret_val)
			return ret_val;
	}
	return E1000_SUCCESS;
}

static int32_t
em_wait_autoneg(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t i;
	uint16_t phy_data;
	DEBUGFUNC("em_wait_autoneg");
	DEBUGOUT("Waiting for Auto-Neg to complete.\n");

	/* We will wait for autoneg to complete or 4.5 seconds to expire. */
	for (i = PHY_AUTO_NEG_TIME; i > 0; i--) {
		/*
		 * Read the MII Status Register and wait for Auto-Neg
		 * Complete bit to be set.
		 */
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);
		if (ret_val)
			return ret_val;
		ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);
		if (ret_val)
			return ret_val;
		if (phy_data & MII_SR_AUTONEG_COMPLETE) {
			return E1000_SUCCESS;
		}
		msec_delay(100);
	}
	return E1000_SUCCESS;
}

static void
em_raise_mdi_clk(struct em_hw *hw, uint32_t *ctrl)
{
	/*
	 * Raise the clock input to the Management Data Clock (by setting the
	 * MDC bit), and then delay 10 microseconds.
	 */
	E1000_WRITE_REG(hw, CTRL, (*ctrl | E1000_CTRL_MDC));
	E1000_WRITE_FLUSH(hw);
	usec_delay(10);
}

static void
em_lower_mdi_clk(struct em_hw *hw, uint32_t *ctrl)
{
	/*
	 * Lower the clock input to the Management Data Clock (by clearing
	 * the MDC bit), and then delay 10 microseconds.
	 */
	E1000_WRITE_REG(hw, CTRL, (*ctrl & ~E1000_CTRL_MDC));
	E1000_WRITE_FLUSH(hw);
	usec_delay(10);
}

static void
em_shift_out_mdi_bits(struct em_hw *hw, uint32_t data, uint16_t count)
{
	uint32_t ctrl;
	uint32_t mask;
	/*
	 * We need to shift "count" number of bits out to the PHY. So, the
	 * value in the "data" parameter will be shifted out to the PHY one
	 * bit at a time. In order to do this, "data" must be broken down
	 * into bits.
	 */
	mask = 0x01;
	mask <<= (count - 1);

	ctrl = E1000_READ_REG(hw, CTRL);

	/* Set MDIO_DIR and MDC_DIR direction bits to be used as output 
	 * pins. 
	 */
	ctrl |= (E1000_CTRL_MDIO_DIR | E1000_CTRL_MDC_DIR);

	while (mask) {
		/*
		 * A "1" is shifted out to the PHY by setting the MDIO bit to
		 * "1" and then raising and lowering the Management Data
		 * Clock. A "0" is shifted out to the PHY by setting the MDIO
		 * bit to "0" and then raising and lowering the clock.
		 */
		if (data & mask)
			ctrl |= E1000_CTRL_MDIO;
		else
			ctrl &= ~E1000_CTRL_MDIO;

		E1000_WRITE_REG(hw, CTRL, ctrl);
		E1000_WRITE_FLUSH(hw);

		usec_delay(10);

		em_raise_mdi_clk(hw, &ctrl);
		em_lower_mdi_clk(hw, &ctrl);

		mask = mask >> 1;
	}
}

static uint16_t
em_shift_in_mdi_bits(struct em_hw *hw)
{
	uint32_t ctrl;
	uint16_t data = 0;
	uint8_t  i;
	/*
	 * In order to read a register from the PHY, we need to shift in a
	 * total of 18 bits from the PHY. The first two bit (turnaround)
	 * times are used to avoid contention on the MDIO pin when a read
	 * operation is performed. These two bits are ignored by us and
	 * thrown away. Bits are "shifted in" by raising the input to the
	 * Management Data Clock (setting the MDC bit), and then reading the
	 * value of the MDIO bit.
	 */
	ctrl = E1000_READ_REG(hw, CTRL);
	/*
	 * Clear MDIO_DIR (SWDPIO1) to indicate this bit is to be used as
	 * input.
	 */
	ctrl &= ~E1000_CTRL_MDIO_DIR;
	ctrl &= ~E1000_CTRL_MDIO;

	E1000_WRITE_REG(hw, CTRL, ctrl);
	E1000_WRITE_FLUSH(hw);
	/*
	 * Raise and Lower the clock before reading in the data. This
	 * accounts for the turnaround bits. The first clock occurred when we
	 * clocked out the last bit of the Register Address.
	 */
	em_raise_mdi_clk(hw, &ctrl);
	em_lower_mdi_clk(hw, &ctrl);

	for (data = 0, i = 0; i < 16; i++) {
		data = data << 1;
		em_raise_mdi_clk(hw, &ctrl);
		ctrl = E1000_READ_REG(hw, CTRL);
		/* Check to see if we shifted in a "1". */
		if (ctrl & E1000_CTRL_MDIO)
			data |= 1;
		em_lower_mdi_clk(hw, &ctrl);
	}

	em_raise_mdi_clk(hw, &ctrl);
	em_lower_mdi_clk(hw, &ctrl);

	return data;
}

static int32_t
em_swfw_sync_acquire(struct em_hw *hw, uint16_t mask)
{
	uint32_t swfw_sync = 0;
	uint32_t swmask = mask;
	uint32_t fwmask = mask << 16;
	int32_t  timeout = 200;
	DEBUGFUNC("em_swfw_sync_acquire");

	if (hw->swfwhw_semaphore_present)
		return em_get_software_flag(hw);

	if (!hw->swfw_sync_present)
		return em_get_hw_eeprom_semaphore(hw);

	while (timeout) {
		if (em_get_hw_eeprom_semaphore(hw))
			return -E1000_ERR_SWFW_SYNC;

		swfw_sync = E1000_READ_REG(hw, SW_FW_SYNC);
		if (!(swfw_sync & (fwmask | swmask))) {
			break;
		}
		/* 
		 * firmware currently using resource (fwmask)
		 * or other software thread currently using resource (swmask)
		 */
		em_put_hw_eeprom_semaphore(hw);
		msec_delay_irq(5);
		timeout--;
	}

	if (!timeout) {
		DEBUGOUT("Driver can't access resource, SW_FW_SYNC timeout."
		    "\n");
		return -E1000_ERR_SWFW_SYNC;
	}
	swfw_sync |= swmask;
	E1000_WRITE_REG(hw, SW_FW_SYNC, swfw_sync);

	em_put_hw_eeprom_semaphore(hw);
	return E1000_SUCCESS;
}

static void
em_swfw_sync_release(struct em_hw *hw, uint16_t mask)
{
	uint32_t swfw_sync;
	uint32_t swmask = mask;
	DEBUGFUNC("em_swfw_sync_release");

	if (hw->swfwhw_semaphore_present) {
		em_release_software_flag(hw);
		return;
	}
	if (!hw->swfw_sync_present) {
		em_put_hw_eeprom_semaphore(hw);
		return;
	}
	/*
	 * if (em_get_hw_eeprom_semaphore(hw)) return -E1000_ERR_SWFW_SYNC;
	 */
	while (em_get_hw_eeprom_semaphore(hw) != E1000_SUCCESS);
	/* empty */

	swfw_sync = E1000_READ_REG(hw, SW_FW_SYNC);
	swfw_sync &= ~swmask;
	E1000_WRITE_REG(hw, SW_FW_SYNC, swfw_sync);

	em_put_hw_eeprom_semaphore(hw);
}

static int32_t
em_access_phy_wakeup_reg_bm(struct em_hw *hw, uint32_t reg_addr,
    uint16_t *phy_data, boolean_t read)
{
	int32_t ret_val;
	uint16_t reg = BM_PHY_REG_NUM(reg_addr);
	uint16_t phy_reg = 0;

	/* All operations in this function are phy address 1 */
	hw->phy_addr = 1;

	/* Set page 769 */
	em_write_phy_reg_ex(hw, IGP01E1000_PHY_PAGE_SELECT,
	    (BM_WUC_ENABLE_PAGE << PHY_PAGE_SHIFT));

	ret_val = em_read_phy_reg_ex(hw, BM_WUC_ENABLE_REG, &phy_reg);
	if (ret_val)
		goto out;

	/* First clear bit 4 to avoid a power state change */
	phy_reg &= ~(BM_WUC_HOST_WU_BIT);
	ret_val = em_write_phy_reg_ex(hw, BM_WUC_ENABLE_REG, phy_reg);
	if (ret_val)
		goto out;

	/* Write bit 2 = 1, and clear bit 4 to 769_17 */
	ret_val = em_write_phy_reg_ex(hw, BM_WUC_ENABLE_REG,
	    phy_reg | BM_WUC_ENABLE_BIT);
	if (ret_val)
		goto out;

	/* Select page 800 */
	ret_val = em_write_phy_reg_ex(hw, IGP01E1000_PHY_PAGE_SELECT,
	    (BM_WUC_PAGE << PHY_PAGE_SHIFT));

	/* Write the page 800 offset value using opcode 0x11 */
	ret_val = em_write_phy_reg_ex(hw, BM_WUC_ADDRESS_OPCODE, reg);
	if (ret_val)
		goto out;

	if (read)
	        /* Read the page 800 value using opcode 0x12 */
		ret_val = em_read_phy_reg_ex(hw, BM_WUC_DATA_OPCODE,
		    phy_data);
	else
	        /* Write the page 800 value using opcode 0x12 */
		ret_val = em_write_phy_reg_ex(hw, BM_WUC_DATA_OPCODE,
		    *phy_data);

	if (ret_val)
		goto out;

	/*
	 * Restore 769_17.2 to its original value
	 * Set page 769
	 */
	em_write_phy_reg_ex(hw, IGP01E1000_PHY_PAGE_SELECT,
	    (BM_WUC_ENABLE_PAGE << PHY_PAGE_SHIFT));

	/* Clear 769_17.2 */
	ret_val = em_write_phy_reg_ex(hw, BM_WUC_ENABLE_REG, phy_reg);
	if (ret_val)
		goto out;

out:
	return ret_val;
}

static int32_t
em_access_phy_debug_regs_hv(struct em_hw *hw, uint32_t reg_addr,
    uint16_t *phy_data, boolean_t read)
{
	int32_t ret_val;
	uint32_t addr_reg = 0;
	uint32_t data_reg = 0;

	/* This takes care of the difference with desktop vs mobile phy */
	addr_reg = (hw->phy_type == em_phy_82578) ?
	           I82578_PHY_ADDR_REG : I82577_PHY_ADDR_REG;
	data_reg = addr_reg + 1;

	/* All operations in this function are phy address 2 */
	hw->phy_addr = 2;

	/* masking with 0x3F to remove the page from offset */
	ret_val = em_write_phy_reg_ex(hw, addr_reg, (uint16_t)reg_addr & 0x3F);
	if (ret_val) {
		printf("Could not write PHY the HV address register\n");
		goto out;
	}

	/* Read or write the data value next */
	if (read)
		ret_val = em_read_phy_reg_ex(hw, data_reg, phy_data);
	else
		ret_val = em_write_phy_reg_ex(hw, data_reg, *phy_data);

	if (ret_val) {
		printf("Could not read data value from HV data register\n");
		goto out;
	}

out:
	return ret_val;
}

static int32_t
em_access_phy_reg_hv(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data,
    boolean_t read)
{
	uint32_t ret_val;
	uint16_t swfw;
	uint16_t page = BM_PHY_REG_PAGE(reg_addr);
	uint16_t reg = BM_PHY_REG_NUM(reg_addr);

	DEBUGFUNC("em_access_phy_reg_hv");

	swfw = E1000_SWFW_PHY0_SM;

	if (em_swfw_sync_acquire(hw, swfw))
		return -E1000_ERR_SWFW_SYNC;

	if (page == BM_WUC_PAGE) {
		ret_val = em_access_phy_wakeup_reg_bm(hw, reg_addr,
		    phy_data, read);
		goto release;
	}

	if (page >= HV_INTC_FC_PAGE_START)
		hw->phy_addr = 1;
	else
		hw->phy_addr = 2;

	if (page == HV_INTC_FC_PAGE_START)
		page = 0;

	/*
	 * Workaround MDIO accesses being disabled after entering IEEE Power
	 * Down (whenever bit 11 of the PHY Control register is set)
	 */
	if (!read &&
	    (hw->phy_type == em_phy_82578) &&
	    (hw->phy_revision >= 1) &&
	    (hw->phy_addr == 2) &&
	    ((MAX_PHY_REG_ADDRESS & reg) == 0) &&
	    (*phy_data & (1 << 11))) {
		uint16_t data2 = 0x7EFF;

		ret_val = em_access_phy_debug_regs_hv(hw, (1 << 6) | 0x3,
		    &data2, FALSE);
		if (ret_val)
			return ret_val;
	}

	if (reg_addr > MAX_PHY_MULTI_PAGE_REG) {
		ret_val = em_write_phy_reg_ex(hw, IGP01E1000_PHY_PAGE_SELECT,
		    (page << PHY_PAGE_SHIFT));
		if (ret_val)
			return ret_val;
	}
	if (read)
		ret_val = em_read_phy_reg_ex(hw, MAX_PHY_REG_ADDRESS & reg,
		    phy_data);
	else
		ret_val = em_write_phy_reg_ex(hw, MAX_PHY_REG_ADDRESS & reg,
		    *phy_data);
release:
	em_swfw_sync_release(hw, swfw);
	return ret_val;
}

static int32_t
em_read_phy_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data)
{
	uint32_t ret_val;
	uint16_t swfw;
	DEBUGFUNC("em_read_phy_reg");

	if (hw->mac_type >= em_pchlan)
		return (em_access_phy_reg_hv(hw, reg_addr, phy_data, TRUE));

	if (((hw->mac_type == em_80003es2lan) || (hw->mac_type == em_82575) ||
	    (hw->mac_type == em_82576)) &&
	    (E1000_READ_REG(hw, STATUS) & E1000_STATUS_FUNC_1)) {
		swfw = E1000_SWFW_PHY1_SM;
	} else {
		swfw = E1000_SWFW_PHY0_SM;
	}
	if (em_swfw_sync_acquire(hw, swfw))
		return -E1000_ERR_SWFW_SYNC;

	if ((hw->phy_type == em_phy_igp ||
	    hw->phy_type == em_phy_igp_3 ||
	    hw->phy_type == em_phy_igp_2) &&
	    (reg_addr > MAX_PHY_MULTI_PAGE_REG)) {
		ret_val = em_write_phy_reg_ex(hw, IGP01E1000_PHY_PAGE_SELECT,
		    (uint16_t) reg_addr);
		if (ret_val) {
			em_swfw_sync_release(hw, swfw);
			return ret_val;
		}
	} else if (hw->phy_type == em_phy_gg82563) {
		if (((reg_addr & MAX_PHY_REG_ADDRESS) > MAX_PHY_MULTI_PAGE_REG) ||
		    (hw->mac_type == em_80003es2lan)) {
			/* Select Configuration Page */
			if ((reg_addr & MAX_PHY_REG_ADDRESS) <
			    GG82563_MIN_ALT_REG) {
				ret_val = em_write_phy_reg_ex(hw,
				    GG82563_PHY_PAGE_SELECT, 
				    (uint16_t) ((uint16_t) reg_addr >> 
				    GG82563_PAGE_SHIFT));
			} else {
				/*
				 * Use Alternative Page Select register to
				 * access registers 30 and 31
				 */
				ret_val = em_write_phy_reg_ex(hw,
				    GG82563_PHY_PAGE_SELECT_ALT,
				    (uint16_t) ((uint16_t) reg_addr >> 
				    GG82563_PAGE_SHIFT));
			}

			if (ret_val) {
				em_swfw_sync_release(hw, swfw);
				return ret_val;
			}
		}
	} else if ((hw->phy_type == em_phy_bm) && (hw->phy_revision == 1)) {
		if (reg_addr > MAX_PHY_MULTI_PAGE_REG) {
			ret_val = em_write_phy_reg_ex(hw, BM_PHY_PAGE_SELECT,
			    (uint16_t) ((uint16_t) reg_addr >> 
			    PHY_PAGE_SHIFT));
			if (ret_val)
				return ret_val;
		}
	}
	ret_val = em_read_phy_reg_ex(hw, MAX_PHY_REG_ADDRESS & reg_addr,
	    phy_data);

	em_swfw_sync_release(hw, swfw);
	return ret_val;
}

static int32_t
em_read_phy_reg_ex(struct em_hw *hw, uint32_t reg_addr, uint16_t *phy_data)
{
	uint32_t i;
	uint32_t mdic = 0;
	DEBUGFUNC("em_read_phy_reg_ex");

	/* SGMII active is only set on some specific chips */
	if (hw->sgmii_active && !em_sgmii_uses_mdio_82575(hw)) {
		if (reg_addr > E1000_MAX_SGMII_PHY_REG_ADDR) {
			DEBUGOUT1("PHY Address %d is out of range\n", reg_addr);
			return -E1000_ERR_PARAM;
		}
		return em_read_phy_reg_i2c(hw, reg_addr, phy_data);
	}
	if (reg_addr > MAX_PHY_REG_ADDRESS) {
		DEBUGOUT1("PHY Address %d is out of range\n", reg_addr);
		return -E1000_ERR_PARAM;
	}
	if (hw->mac_type == em_icp_xxxx) {
		*phy_data = gcu_miibus_readreg(hw, hw->icp_xxxx_port_num,
		    reg_addr);
		return E1000_SUCCESS;
	}
	if (hw->mac_type > em_82543) {
		/*
		 * Set up Op-code, Phy Address, and register address in the
		 * MDI Control register.  The MAC will take care of
		 * interfacing with the PHY to retrieve the desired data.
		 */
		mdic = ((reg_addr << E1000_MDIC_REG_SHIFT) |
		    (hw->phy_addr << E1000_MDIC_PHY_SHIFT) |
		    (E1000_MDIC_OP_READ));

		E1000_WRITE_REG(hw, MDIC, mdic);

		/*
		 * Poll the ready bit to see if the MDI read completed
		 * Increasing the time out as testing showed failures with
		 * the lower time out (from FreeBSD driver)
		 */
		for (i = 0; i < 1960; i++) {
			usec_delay(50);
			mdic = E1000_READ_REG(hw, MDIC);
			if (mdic & E1000_MDIC_READY)
				break;
		}
		if (!(mdic & E1000_MDIC_READY)) {
			DEBUGOUT("MDI Read did not complete\n");
			return -E1000_ERR_PHY;
		}
		if (mdic & E1000_MDIC_ERROR) {
			DEBUGOUT("MDI Error\n");
			return -E1000_ERR_PHY;
		}
		*phy_data = (uint16_t) mdic;

		if (hw->mac_type >= em_pch2lan)
			usec_delay(100);
	} else {
		/*
		 * We must first send a preamble through the MDIO pin to
		 * signal the beginning of an MII instruction.  This is done
		 * by sending 32 consecutive "1" bits.
		 */
		em_shift_out_mdi_bits(hw, PHY_PREAMBLE, PHY_PREAMBLE_SIZE);
		/*
		 * Now combine the next few fields that are required for a
		 * read operation.  We use this method instead of calling the
		 * em_shift_out_mdi_bits routine five different times. The
		 * format of a MII read instruction consists of a shift out
		 * of 14 bits and is defined as follows: <Preamble><SOF><Op
		 * Code><Phy Addr><Reg Addr> followed by a shift in of 18
		 * bits.  This first two bits shifted in are TurnAround bits
		 * used to avoid contention on the MDIO pin when a READ
		 * operation is performed.  These two bits are thrown away
		 * followed by a shift in of 16 bits which contains the
		 * desired data.
		 */
		mdic = ((reg_addr) | (hw->phy_addr << 5) |
		    (PHY_OP_READ << 10) | (PHY_SOF << 12));

		em_shift_out_mdi_bits(hw, mdic, 14);
		/*
		 * Now that we've shifted out the read command to the MII, we
		 * need to "shift in" the 16-bit value (18 total bits) of the
		 * requested PHY register address.
		 */
		*phy_data = em_shift_in_mdi_bits(hw);
	}
	return E1000_SUCCESS;
}

static int32_t
em_write_phy_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t phy_data)
{
	uint32_t ret_val;
	DEBUGFUNC("em_write_phy_reg");

	if (hw->mac_type >= em_pchlan)
		return (em_access_phy_reg_hv(hw, reg_addr, &phy_data, FALSE));

	if (em_swfw_sync_acquire(hw, hw->swfw))
		return -E1000_ERR_SWFW_SYNC;

	if ((hw->phy_type == em_phy_igp ||
	    hw->phy_type == em_phy_igp_3 ||
	    hw->phy_type == em_phy_igp_2) &&
	    (reg_addr > MAX_PHY_MULTI_PAGE_REG)) {
		ret_val = em_write_phy_reg_ex(hw, IGP01E1000_PHY_PAGE_SELECT,
		    (uint16_t) reg_addr);
		if (ret_val) {
			em_swfw_sync_release(hw, hw->swfw);
			return ret_val;
		}
	} else if (hw->phy_type == em_phy_gg82563) {
		if (((reg_addr & MAX_PHY_REG_ADDRESS) > MAX_PHY_MULTI_PAGE_REG) ||
		    (hw->mac_type == em_80003es2lan)) {
			/* Select Configuration Page */
			if ((reg_addr & MAX_PHY_REG_ADDRESS) < 
			    GG82563_MIN_ALT_REG) {
				ret_val = em_write_phy_reg_ex(hw, 
				    GG82563_PHY_PAGE_SELECT,
				    (uint16_t) ((uint16_t) reg_addr >> 
				    GG82563_PAGE_SHIFT));
			} else {
				/*
				 * Use Alternative Page Select register to
				 * access registers 30 and 31
				 */
				ret_val = em_write_phy_reg_ex(hw,
				    GG82563_PHY_PAGE_SELECT_ALT,
				    (uint16_t) ((uint16_t) reg_addr >> 
				    GG82563_PAGE_SHIFT));
			}

			if (ret_val) {
				em_swfw_sync_release(hw, hw->swfw);
				return ret_val;
			}
		}
	} else if ((hw->phy_type == em_phy_bm) && (hw->phy_revision == 1)) {
		if (reg_addr > MAX_PHY_MULTI_PAGE_REG) {
			ret_val = em_write_phy_reg_ex(hw, BM_PHY_PAGE_SELECT,
			    (uint16_t) ((uint16_t) reg_addr >> 
			    PHY_PAGE_SHIFT));
			if (ret_val)
				return ret_val;
		}
	}
	ret_val = em_write_phy_reg_ex(hw, MAX_PHY_REG_ADDRESS & reg_addr,
	    phy_data);

	em_swfw_sync_release(hw, hw->swfw);
	return ret_val;
}

static int32_t
em_write_phy_reg_ex(struct em_hw *hw, uint32_t reg_addr, uint16_t phy_data)
{
	uint32_t i;
	uint32_t mdic = 0;
	DEBUGFUNC("em_write_phy_reg_ex");

	/* SGMII active is only set on some specific chips */
	if (hw->sgmii_active && !em_sgmii_uses_mdio_82575(hw)) {
		if (reg_addr > E1000_MAX_SGMII_PHY_REG_ADDR) {
			DEBUGOUT1("PHY Address %d is out of range\n", reg_addr);
			return -E1000_ERR_PARAM;
		}
		return em_write_phy_reg_i2c(hw, reg_addr, phy_data);
	}
	if (reg_addr > MAX_PHY_REG_ADDRESS) {
		DEBUGOUT1("PHY Address %d is out of range\n", reg_addr);
		return -E1000_ERR_PARAM;
	}
	if (hw->mac_type == em_icp_xxxx) {
		gcu_miibus_writereg(hw, hw->icp_xxxx_port_num,
		    reg_addr, phy_data);
		return E1000_SUCCESS;
	}
	if (hw->mac_type > em_82543) {
		/*
		 * Set up Op-code, Phy Address, register address, and data
		 * intended for the PHY register in the MDI Control register.
		 * The MAC will take care of interfacing with the PHY to send
		 * the desired data.
		 */
		mdic = (((uint32_t) phy_data) |
			(reg_addr << E1000_MDIC_REG_SHIFT) |
			(hw->phy_addr << E1000_MDIC_PHY_SHIFT) |
			(E1000_MDIC_OP_WRITE));

		E1000_WRITE_REG(hw, MDIC, mdic);

		/* Poll the ready bit to see if the MDI read completed */
		for (i = 0; i < 641; i++) {
			usec_delay(5);
			mdic = E1000_READ_REG(hw, MDIC);
			if (mdic & E1000_MDIC_READY)
				break;
		}
		if (!(mdic & E1000_MDIC_READY)) {
			DEBUGOUT("MDI Write did not complete\n");
			return -E1000_ERR_PHY;
		}

		if (hw->mac_type >= em_pch2lan)
			usec_delay(100);
	} else {
		/*
		 * We'll need to use the SW defined pins to shift the write
		 * command out to the PHY. We first send a preamble to the
		 * PHY to signal the beginning of the MII instruction.  This
		 * is done by sending 32 consecutive "1" bits.
		 */
		em_shift_out_mdi_bits(hw, PHY_PREAMBLE, PHY_PREAMBLE_SIZE);
		/*
		 * Now combine the remaining required fields that will
		 * indicate a write operation. We use this method instead of
		 * calling the em_shift_out_mdi_bits routine for each field
		 * in the command. The format of a MII write instruction is
		 * as follows: <Preamble><SOF><Op Code><Phy Addr><Reg
		 * Addr><Turnaround><Data>.
		 */
		mdic = ((PHY_TURNAROUND) | (reg_addr << 2) | 
		    (hw->phy_addr << 7) | (PHY_OP_WRITE << 12) | 
		    (PHY_SOF << 14));
		mdic <<= 16;
		mdic |= (uint32_t) phy_data;

		em_shift_out_mdi_bits(hw, mdic, 32);
	}

	return E1000_SUCCESS;
}

static int32_t
em_read_kmrn_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t *data)
{
	uint32_t reg_val;
	DEBUGFUNC("em_read_kmrn_reg");

	if (em_swfw_sync_acquire(hw, hw->swfw))
		return -E1000_ERR_SWFW_SYNC;

	/* Write register address */
	reg_val = ((reg_addr << E1000_KUMCTRLSTA_OFFSET_SHIFT) &
	    E1000_KUMCTRLSTA_OFFSET) |
	    E1000_KUMCTRLSTA_REN;

	E1000_WRITE_REG(hw, KUMCTRLSTA, reg_val);
	usec_delay(2);

	/* Read the data returned */
	reg_val = E1000_READ_REG(hw, KUMCTRLSTA);
	*data = (uint16_t) reg_val;

	em_swfw_sync_release(hw, hw->swfw);
	return E1000_SUCCESS;
}

static int32_t
em_write_kmrn_reg(struct em_hw *hw, uint32_t reg_addr, uint16_t data)
{
	uint32_t reg_val;
	DEBUGFUNC("em_write_kmrn_reg");

	if (em_swfw_sync_acquire(hw, hw->swfw))
		return -E1000_ERR_SWFW_SYNC;

	reg_val = ((reg_addr << E1000_KUMCTRLSTA_OFFSET_SHIFT) &
	    E1000_KUMCTRLSTA_OFFSET) | data;

	E1000_WRITE_REG(hw, KUMCTRLSTA, reg_val);
	usec_delay(2);

	em_swfw_sync_release(hw, hw->swfw);
	return E1000_SUCCESS;
}

static int
em_sgmii_uses_mdio_82575(struct em_hw *hw)
{
	uint32_t reg = 0;
	int ext_mdio = 0;

	DEBUGFUNC("em_sgmii_uses_mdio_82575");

	switch (hw->mac_type) {
	case em_82575:
	case em_82576:
		reg = E1000_READ_REG(hw, MDIC);
		ext_mdio = !!(reg & E1000_MDIC_DEST);
		break;
	case em_82580:
	case em_i350:
	case em_i210:
		reg = E1000_READ_REG(hw, MDICNFG);
		ext_mdio = !!(reg & E1000_MDICNFG_EXT_MDIO);
		break;
	default:
		break;
	}
	return ext_mdio;
}

static int32_t
em_read_phy_reg_i2c(struct em_hw *hw, uint32_t offset, uint16_t *data)
{
	uint32_t i, i2ccmd = 0;

	DEBUGFUNC("em_read_phy_reg_i2c");

	/* Set up Op-code, Phy Address, and register address in the I2CCMD
	 * register.  The MAC will take care of interfacing with the
	 * PHY to retrieve the desired data.
	 */
	i2ccmd = ((offset << E1000_I2CCMD_REG_ADDR_SHIFT) |
		  (hw->phy_addr << E1000_I2CCMD_PHY_ADDR_SHIFT) |
		  (E1000_I2CCMD_OPCODE_READ));

	E1000_WRITE_REG(hw, I2CCMD, i2ccmd);

	/* Poll the ready bit to see if the I2C read completed */
	for (i = 0; i < E1000_I2CCMD_PHY_TIMEOUT; i++) {
		usec_delay(50);
		i2ccmd = E1000_READ_REG(hw, I2CCMD);
		if (i2ccmd & E1000_I2CCMD_READY)
			break;
	}
	if (!(i2ccmd & E1000_I2CCMD_READY)) {
		DEBUGOUT("I2CCMD Read did not complete\n");
		return -E1000_ERR_PHY;
	}
	if (i2ccmd & E1000_I2CCMD_ERROR) {
		DEBUGOUT("I2CCMD Error bit set\n");
		return -E1000_ERR_PHY;
	}

	/* Need to byte-swap the 16-bit value. */
	*data = ((i2ccmd >> 8) & 0x00FF) | ((i2ccmd << 8) & 0xFF00);

	return E1000_SUCCESS;
}

static int32_t
em_write_phy_reg_i2c(struct em_hw *hw, uint32_t offset, uint16_t data)
{
	uint32_t i, i2ccmd = 0;
	uint16_t phy_data_swapped;

	DEBUGFUNC("em_write_phy_reg_i2c");

	/* Prevent overwriting SFP I2C EEPROM which is at A0 address.*/
	if ((hw->phy_addr == 0) || (hw->phy_addr > 7)) {
		DEBUGOUT1("PHY I2C Address %d is out of range.\n",
			  hw->phy_addr);
		return -E1000_ERR_CONFIG;
	}

	/* Swap the data bytes for the I2C interface */
	phy_data_swapped = ((data >> 8) & 0x00FF) | ((data << 8) & 0xFF00);

	/* Set up Op-code, Phy Address, and register address in the I2CCMD
	 * register.  The MAC will take care of interfacing with the
	 * PHY to retrieve the desired data.
	 */
	i2ccmd = ((offset << E1000_I2CCMD_REG_ADDR_SHIFT) |
		  (hw->phy_addr << E1000_I2CCMD_PHY_ADDR_SHIFT) |
		  E1000_I2CCMD_OPCODE_WRITE |
		  phy_data_swapped);

	E1000_WRITE_REG(hw, I2CCMD, i2ccmd);

	/* Poll the ready bit to see if the I2C read completed */
	for (i = 0; i < E1000_I2CCMD_PHY_TIMEOUT; i++) {
		usec_delay(50);
		i2ccmd = E1000_READ_REG(hw, I2CCMD);
		if (i2ccmd & E1000_I2CCMD_READY)
			break;
	}
	if (!(i2ccmd & E1000_I2CCMD_READY)) {
		DEBUGOUT("I2CCMD Write did not complete\n");
		return -E1000_ERR_PHY;
	}
	if (i2ccmd & E1000_I2CCMD_ERROR) {
		DEBUGOUT("I2CCMD Error bit set\n");
		return -E1000_ERR_PHY;
	}

	return E1000_SUCCESS;
}

static int32_t
em_read_sfp_data_byte(struct em_hw *hw, uint16_t offset, uint8_t *data)
{
	uint32_t i = 0;
	uint32_t i2ccmd = 0;
	uint32_t data_local = 0;

	DEBUGFUNC("em_read_sfp_data_byte");

	if (offset > E1000_I2CCMD_SFP_DIAG_ADDR(255)) {
		DEBUGOUT("I2CCMD command address exceeds upper limit\n");
		return -E1000_ERR_PHY;
	}

	/* Set up Op-code, EEPROM Address,in the I2CCMD
	 * register. The MAC will take care of interfacing with the
	 * EEPROM to retrieve the desired data.
	 */
	i2ccmd = ((offset << E1000_I2CCMD_REG_ADDR_SHIFT) |
		  E1000_I2CCMD_OPCODE_READ);

	E1000_WRITE_REG(hw, I2CCMD, i2ccmd);

	/* Poll the ready bit to see if the I2C read completed */
	for (i = 0; i < E1000_I2CCMD_PHY_TIMEOUT; i++) {
		usec_delay(50);
		data_local = E1000_READ_REG(hw, I2CCMD);
		if (data_local & E1000_I2CCMD_READY)
			break;
	}
	if (!(data_local & E1000_I2CCMD_READY)) {
		DEBUGOUT("I2CCMD Read did not complete\n");
		return -E1000_ERR_PHY;
	}
	if (data_local & E1000_I2CCMD_ERROR) {
		DEBUGOUT("I2CCMD Error bit set\n");
		return -E1000_ERR_PHY;
	}
	*data = (uint8_t) data_local & 0xFF;

	return E1000_SUCCESS;
}

static int32_t
em_phy_hw_reset(struct em_hw *hw)
{
	uint32_t ctrl, ctrl_ext;
	uint32_t led_ctrl;
	int32_t  ret_val;
	DEBUGFUNC("em_phy_hw_reset");
	/*
	 * In the case of the phy reset being blocked, it's not an error, we
	 * simply return success without performing the reset.
	 */
	ret_val = em_check_phy_reset_block(hw);
	if (ret_val)
		return E1000_SUCCESS;

	DEBUGOUT("Resetting Phy...\n");

	if (hw->mac_type > em_82543 && hw->mac_type != em_icp_xxxx) {
		if (em_swfw_sync_acquire(hw, hw->swfw)) {
			DEBUGOUT("Unable to acquire swfw sync\n");
			return -E1000_ERR_SWFW_SYNC;
		}
		/*
		 * Read the device control register and assert the
		 * E1000_CTRL_PHY_RST bit. Then, take it out of reset. For
		 * pre-em_82571 hardware, we delay for 10ms between the
		 * assert and deassert.  For em_82571 hardware and later, we
		 * instead delay for 50us between and 10ms after the
		 * deassertion.
		 */
		ctrl = E1000_READ_REG(hw, CTRL);
		E1000_WRITE_REG(hw, CTRL, ctrl | E1000_CTRL_PHY_RST);
		E1000_WRITE_FLUSH(hw);

		if (hw->mac_type < em_82571)
			msec_delay(10);
		else
			usec_delay(100);

		E1000_WRITE_REG(hw, CTRL, ctrl);
		E1000_WRITE_FLUSH(hw);

		if (hw->mac_type >= em_82571)
			msec_delay_irq(10);
		em_swfw_sync_release(hw, hw->swfw);
		/*
		 * the M88E1141_E_PHY_ID might need reset here, but nothing
		 * proves it
		 */
	} else {
		/*
		 * Read the Extended Device Control Register, assert the
		 * PHY_RESET_DIR bit to put the PHY into reset. Then, take it
		 * out of reset.
		 */
		ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
		ctrl_ext |= E1000_CTRL_EXT_SDP4_DIR;
		ctrl_ext &= ~E1000_CTRL_EXT_SDP4_DATA;
		E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
		E1000_WRITE_FLUSH(hw);
		msec_delay(10);
		ctrl_ext |= E1000_CTRL_EXT_SDP4_DATA;
		E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
		E1000_WRITE_FLUSH(hw);
	}
	usec_delay(150);

	if ((hw->mac_type == em_82541) || (hw->mac_type == em_82547)) {
		/* Configure activity LED after PHY reset */
		led_ctrl = E1000_READ_REG(hw, LEDCTL);
		led_ctrl &= IGP_ACTIVITY_LED_MASK;
		led_ctrl |= (IGP_ACTIVITY_LED_ENABLE | IGP_LED3_MODE);
		E1000_WRITE_REG(hw, LEDCTL, led_ctrl);
	}
	/* Wait for FW to finish PHY configuration. */
	ret_val = em_get_phy_cfg_done(hw);
	if (ret_val != E1000_SUCCESS)
		return ret_val;
	em_release_software_semaphore(hw);

	if ((hw->mac_type == em_ich8lan) && (hw->phy_type == em_phy_igp_3))
		ret_val = em_init_lcd_from_nvm(hw);

	return ret_val;
}

static int32_t
em_oem_bits_config_pchlan(struct em_hw *hw, boolean_t d0_state)
{
	int32_t  ret_val = E1000_SUCCESS;
	uint32_t mac_reg;
	uint16_t oem_reg;
	uint16_t swfw = E1000_SWFW_PHY0_SM;

	if (hw->mac_type < em_pchlan)
		return ret_val;

	ret_val = em_swfw_sync_acquire(hw, swfw);
	if (ret_val)
		return ret_val;

	if (hw->mac_type == em_pchlan) {
		mac_reg = E1000_READ_REG(hw, EXTCNF_CTRL);
		if (mac_reg & E1000_EXTCNF_CTRL_OEM_WRITE_ENABLE)
			goto out;
	}

	mac_reg = E1000_READ_REG(hw, FEXTNVM);
	if (!(mac_reg & FEXTNVM_SW_CONFIG_ICH8M))
		goto out;

	mac_reg = E1000_READ_REG(hw, PHY_CTRL);

	ret_val = em_read_phy_reg(hw, HV_OEM_BITS, &oem_reg);
	if (ret_val)
		goto out;

	oem_reg &= ~(HV_OEM_BITS_GBE_DIS | HV_OEM_BITS_LPLU);

	if (d0_state) {
		if (mac_reg & E1000_PHY_CTRL_GBE_DISABLE)
			oem_reg |= HV_OEM_BITS_GBE_DIS;

		if (mac_reg & E1000_PHY_CTRL_D0A_LPLU)
			oem_reg |= HV_OEM_BITS_LPLU;
		/* Restart auto-neg to activate the bits */
		if (!em_check_phy_reset_block(hw))
			oem_reg |= HV_OEM_BITS_RESTART_AN;

	} else {
		if (mac_reg & (E1000_PHY_CTRL_GBE_DISABLE |
		    E1000_PHY_CTRL_NOND0A_GBE_DISABLE))
			oem_reg |= HV_OEM_BITS_GBE_DIS;

		if (mac_reg & (E1000_PHY_CTRL_D0A_LPLU |
		    E1000_PHY_CTRL_NOND0A_LPLU))
			oem_reg |= HV_OEM_BITS_LPLU;
	}

	ret_val = em_write_phy_reg(hw, HV_OEM_BITS, oem_reg);

out:
	em_swfw_sync_release(hw, swfw);

	return ret_val;
}

static int32_t
em_phy_reset(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_phy_reset");
	/*
	 * In the case of the phy reset being blocked, it's not an error, we
	 * simply return success without performing the reset.
	 */
	ret_val = em_check_phy_reset_block(hw);
	if (ret_val)
		return E1000_SUCCESS;

	switch (hw->phy_type) {
	case em_phy_igp:
	case em_phy_igp_2:
	case em_phy_igp_3:
	case em_phy_ife:
		ret_val = em_phy_hw_reset(hw);
		if (ret_val)
			return ret_val;
		break;
	default:
		ret_val = em_read_phy_reg(hw, PHY_CTRL, &phy_data);
		if (ret_val)
			return ret_val;

		phy_data |= MII_CR_RESET;
		ret_val = em_write_phy_reg(hw, PHY_CTRL, phy_data);
		if (ret_val)
			return ret_val;

		usec_delay(1);
		break;
	}

	/* Allow time for h/w to get to a quiescent state after reset */
	msec_delay(10);

	if (hw->phy_type == em_phy_igp || hw->phy_type == em_phy_igp_2)
		em_phy_init_script(hw);

	if (hw->mac_type == em_pchlan) {
		ret_val = em_hv_phy_workarounds_ich8lan(hw);
		if (ret_val)
			return ret_val;
	} else if (hw->mac_type == em_pch2lan) {
		ret_val = em_lv_phy_workarounds_ich8lan(hw);
		if (ret_val)
			return ret_val;
	} else if (hw->mac_type >= em_pch_mtp) {
		ret_val = em_reconfigure_k1_exit_timeout(hw);
		if (ret_val)
			return ret_val;
	}
	
	if (hw->mac_type >= em_pchlan) {
		ret_val = em_oem_bits_config_pchlan(hw, TRUE);
		if (ret_val)
			return ret_val;
	}

	/* Ungate automatic PHY configuration on non-managed 82579 */
	if ((hw->mac_type == em_pch2lan) &&
	    !(E1000_READ_REG(hw, FWSM) & E1000_FWSM_FW_VALID)) {
		msec_delay(10);
		em_gate_hw_phy_config_ich8lan(hw, FALSE);
	}

	if (hw->phy_id == M88E1512_E_PHY_ID) {
		ret_val = em_initialize_M88E1512_phy(hw);
		if (ret_val)
			return ret_val;
	}

	return E1000_SUCCESS;
}

static int32_t
em_kumeran_lock_loss_workaround(struct em_hw *hw)
{
	int32_t  ret_val;
	int32_t  reg;
	int32_t  cnt;
	uint16_t phy_data;
	if (hw->kmrn_lock_loss_workaround_disabled)
		return E1000_SUCCESS;
	/*
	 * Make sure link is up before proceeding.  If not just return.
	 * Attempting this while link is negotiating fouled up link stability
	 */
	ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);
	ret_val = em_read_phy_reg(hw, PHY_STATUS, &phy_data);

	if (phy_data & MII_SR_LINK_STATUS) {
		for (cnt = 0; cnt < 10; cnt++) {
			/* read once to clear */
			ret_val = em_read_phy_reg(hw, IGP3_KMRN_DIAG,
			    &phy_data);
			if (ret_val)
				return ret_val;
			/* and again to get new status */
			ret_val = em_read_phy_reg(hw, IGP3_KMRN_DIAG, &phy_data);
			if (ret_val)
				return ret_val;

			/* check for PCS lock */
			if (!(phy_data & IGP3_KMRN_DIAG_PCS_LOCK_LOSS))
				return E1000_SUCCESS;

			/* Issue PHY reset */
			em_phy_hw_reset(hw);
			msec_delay_irq(5);
		}
		/* Disable GigE link negotiation */
		reg = E1000_READ_REG(hw, PHY_CTRL);
		E1000_WRITE_REG(hw, PHY_CTRL, reg | E1000_PHY_CTRL_GBE_DISABLE
		    | E1000_PHY_CTRL_NOND0A_GBE_DISABLE);

		/* unable to acquire PCS lock */
		return E1000_ERR_PHY;
	}
	return E1000_SUCCESS;
}

static int32_t
em_match_gig_phy(struct em_hw *hw)
{
	int32_t   phy_init_status, ret_val;
	uint16_t  phy_id_high, phy_id_low;
	boolean_t match = FALSE;
	DEBUGFUNC("em_match_gig_phy");

	ret_val = em_read_phy_reg(hw, PHY_ID1, &phy_id_high);
	if (ret_val)
		return ret_val;

	hw->phy_id = (uint32_t) (phy_id_high << 16);
	usec_delay(20);
	ret_val = em_read_phy_reg(hw, PHY_ID2, &phy_id_low);
	if (ret_val)
		return ret_val;

	hw->phy_id |= (uint32_t) (phy_id_low & PHY_REVISION_MASK);
	hw->phy_revision = (uint32_t) phy_id_low & ~PHY_REVISION_MASK;

	switch (hw->mac_type) {
	case em_82543:
		if (hw->phy_id == M88E1000_E_PHY_ID)
			match = TRUE;
		break;
	case em_82544:
		if (hw->phy_id == M88E1000_I_PHY_ID)
			match = TRUE;
		break;
	case em_82540:
	case em_82545:
	case em_82545_rev_3:
	case em_82546:
	case em_82546_rev_3:
		if (hw->phy_id == M88E1011_I_PHY_ID)
			match = TRUE;
		break;
	case em_82541:
	case em_82541_rev_2:
	case em_82547:
	case em_82547_rev_2:
		if (hw->phy_id == IGP01E1000_I_PHY_ID)
			match = TRUE;
		break;
	case em_82573:
		if (hw->phy_id == M88E1111_I_PHY_ID)
			match = TRUE;
		break;
	case em_82574:
		if (hw->phy_id == BME1000_E_PHY_ID)
			match = TRUE;
		break;
	case em_82575:
	case em_82576:
		if (hw->phy_id == M88E1000_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == IGP01E1000_I_PHY_ID)
			match = TRUE;
		if (hw->phy_id == IGP03E1000_E_PHY_ID)
			match = TRUE;
		break;
	case em_82580:
	case em_i210:
	case em_i350:
		if (hw->phy_id == I82580_I_PHY_ID ||
		    hw->phy_id == I210_I_PHY_ID ||
		    hw->phy_id == I347AT4_E_PHY_ID ||
		    hw->phy_id == I350_I_PHY_ID ||
		    hw->phy_id == M88E1111_I_PHY_ID ||
		    hw->phy_id == M88E1112_E_PHY_ID ||
		    hw->phy_id == M88E1543_E_PHY_ID ||
		    hw->phy_id == M88E1512_E_PHY_ID) {
			uint32_t mdic;

			mdic = EM_READ_REG(hw, E1000_MDICNFG);
			if (mdic & E1000_MDICNFG_EXT_MDIO) {
				mdic &= E1000_MDICNFG_PHY_MASK;
				hw->phy_addr = mdic >> E1000_MDICNFG_PHY_SHIFT;
				DEBUGOUT1("MDICNFG PHY ADDR %d",
				    mdic >> E1000_MDICNFG_PHY_SHIFT);
			}
			match = TRUE;
		}
		break;
	case em_80003es2lan:
		if (hw->phy_id == GG82563_E_PHY_ID)
			match = TRUE;
		break;
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
		if (hw->phy_id == IGP03E1000_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == IFE_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == IFE_PLUS_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == IFE_C_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == BME1000_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == I82577_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == I82578_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == I82579_E_PHY_ID)
			match = TRUE;
		break;
	case em_pch_lpt:
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		if (hw->phy_id == I217_E_PHY_ID)
			match = TRUE;
		break;
	case em_icp_xxxx:
		if (hw->phy_id == M88E1141_E_PHY_ID)
			match = TRUE;
		if (hw->phy_id == RTL8211_E_PHY_ID)
			match = TRUE;
		break;
	default:
		DEBUGOUT1("Invalid MAC type %d\n", hw->mac_type);
		return -E1000_ERR_CONFIG;
	}
	phy_init_status = em_set_phy_type(hw);

	if ((match) && (phy_init_status == E1000_SUCCESS)) {
		DEBUGOUT1("PHY ID 0x%X detected\n", hw->phy_id);
		return E1000_SUCCESS;
	}
	DEBUGOUT1("Invalid PHY ID 0x%X\n", hw->phy_id);
	return -E1000_ERR_PHY;
}

static int32_t
em_detect_gig_phy(struct em_hw *hw)
{
	int32_t ret_val, i;
	DEBUGFUNC("em_detect_gig_phy");

	if (hw->phy_id != 0)
		return E1000_SUCCESS;

	/* default phy address, most phys reside here, but not all (ICH10) */
	if (hw->mac_type != em_icp_xxxx)
		hw->phy_addr = 1;
	else
		hw->phy_addr = 0; /* There is a phy at phy_addr 0 on EP80579 */

	/*
	 * The 82571 firmware may still be configuring the PHY.  In this
	 * case, we cannot access the PHY until the configuration is done.
	 * So we explicitly set the PHY values.
	 */
	if (hw->mac_type == em_82571 ||
	    hw->mac_type == em_82572) {
		hw->phy_id = IGP01E1000_I_PHY_ID;
		hw->phy_type = em_phy_igp_2;
		return E1000_SUCCESS;
	}

	/*
	 * Some of the fiber cards dont have a phy, so we must exit cleanly
	 * here
	 */
	if ((hw->media_type == em_media_type_fiber) &&
	    (hw->mac_type == em_82542_rev2_0 ||
	    hw->mac_type == em_82542_rev2_1 ||
	    hw->mac_type == em_82543 ||
	    hw->mac_type == em_82573 ||
	    hw->mac_type == em_82574 ||
	    hw->mac_type == em_80003es2lan)) {
		hw->phy_type = em_phy_undefined;
		return E1000_SUCCESS;
	}

	if ((hw->media_type == em_media_type_internal_serdes ||
	    hw->media_type == em_media_type_fiber) &&
	    hw->mac_type >= em_82575) {
		hw->phy_type = em_phy_undefined;
		return E1000_SUCCESS;
	}

	/*
	 * Up to 82543 (incl), we need reset the phy, or it might not get
	 * detected
	 */
	if (hw->mac_type <= em_82543) {
		ret_val = em_phy_hw_reset(hw);
		if (ret_val)
			return ret_val;
	}
	/*
	 * ESB-2 PHY reads require em_phy_gg82563 to be set because of a
	 * work- around that forces PHY page 0 to be set or the reads fail.
	 * The rest of the code in this routine uses em_read_phy_reg to read
	 * the PHY ID. So for ESB-2 we need to have this set so our reads
	 * won't fail.  If the attached PHY is not a em_phy_gg82563, the
	 * routines below will figure this out as well.
	 */
	if (hw->mac_type == em_80003es2lan)
		hw->phy_type = em_phy_gg82563;

	/* Power on SGMII phy if it is disabled */
	if (hw->mac_type == em_82580 || hw->mac_type == em_i210 ||
	    hw->mac_type == em_i350) {
		uint32_t ctrl_ext = EM_READ_REG(hw, E1000_CTRL_EXT);
		EM_WRITE_REG(hw, E1000_CTRL_EXT,
		    ctrl_ext & ~E1000_CTRL_EXT_SDP3_DATA);
		E1000_WRITE_FLUSH(hw);
		msec_delay(300);
	}

	/* Read the PHY ID Registers to identify which PHY is onboard. */
	for (i = 1; i < 8; i++) {
		/*
		 * hw->phy_addr may be modified down in the call stack,
		 * we can't use it as loop variable.
		 */
		hw->phy_addr = i;
		ret_val = em_match_gig_phy(hw);
		if (ret_val == E1000_SUCCESS)
			return E1000_SUCCESS;
	}
	return -E1000_ERR_PHY;
}

static int32_t
em_phy_reset_dsp(struct em_hw *hw)
{
	int32_t ret_val;
	DEBUGFUNC("em_phy_reset_dsp");

	do {
		if (hw->phy_type != em_phy_gg82563) {
			ret_val = em_write_phy_reg(hw, 29, 0x001d);
			if (ret_val)
				break;
		}
		ret_val = em_write_phy_reg(hw, 30, 0x00c1);
		if (ret_val)
			break;
		ret_val = em_write_phy_reg(hw, 30, 0x0000);
		if (ret_val)
			break;
		ret_val = E1000_SUCCESS;
	} while (0);

	return ret_val;
}

static int32_t
em_init_eeprom_params(struct em_hw *hw)
{
	struct em_eeprom_info *eeprom = &hw->eeprom;
	uint32_t eecd = E1000_READ_REG(hw, EECD);
	int32_t  ret_val = E1000_SUCCESS;
	uint16_t eeprom_size;
	DEBUGFUNC("em_init_eeprom_params");

	switch (hw->mac_type) {
	case em_82542_rev2_0:
	case em_82542_rev2_1:
	case em_82543:
	case em_82544:
		eeprom->type = em_eeprom_microwire;
		eeprom->word_size = 64;
		eeprom->opcode_bits = 3;
		eeprom->address_bits = 6;
		eeprom->delay_usec = 50;
		eeprom->use_eerd = FALSE;
		eeprom->use_eewr = FALSE;
		break;
	case em_82540:
	case em_82545:
	case em_82545_rev_3:
	case em_icp_xxxx:
	case em_82546:
	case em_82546_rev_3:
		eeprom->type = em_eeprom_microwire;
		eeprom->opcode_bits = 3;
		eeprom->delay_usec = 50;
		if (eecd & E1000_EECD_SIZE) {
			eeprom->word_size = 256;
			eeprom->address_bits = 8;
		} else {
			eeprom->word_size = 64;
			eeprom->address_bits = 6;
		}
		eeprom->use_eerd = FALSE;
		eeprom->use_eewr = FALSE;
		break;
	case em_82541:
	case em_82541_rev_2:
	case em_82547:
	case em_82547_rev_2:
		if (eecd & E1000_EECD_TYPE) {
			eeprom->type = em_eeprom_spi;
			eeprom->opcode_bits = 8;
			eeprom->delay_usec = 1;
			if (eecd & E1000_EECD_ADDR_BITS) {
				eeprom->page_size = 32;
				eeprom->address_bits = 16;
			} else {
				eeprom->page_size = 8;
				eeprom->address_bits = 8;
			}
		} else {
			eeprom->type = em_eeprom_microwire;
			eeprom->opcode_bits = 3;
			eeprom->delay_usec = 50;
			if (eecd & E1000_EECD_ADDR_BITS) {
				eeprom->word_size = 256;
				eeprom->address_bits = 8;
			} else {
				eeprom->word_size = 64;
				eeprom->address_bits = 6;
			}
		}
		eeprom->use_eerd = FALSE;
		eeprom->use_eewr = FALSE;
		break;
	case em_82571:
	case em_82572:
		eeprom->type = em_eeprom_spi;
		eeprom->opcode_bits = 8;
		eeprom->delay_usec = 1;
		if (eecd & E1000_EECD_ADDR_BITS) {
			eeprom->page_size = 32;
			eeprom->address_bits = 16;
		} else {
			eeprom->page_size = 8;
			eeprom->address_bits = 8;
		}
		eeprom->use_eerd = FALSE;
		eeprom->use_eewr = FALSE;
		break;
	case em_82573:
	case em_82574:
	case em_82575:
	case em_82576:
	case em_82580:
	case em_i210:
	case em_i350:
		eeprom->type = em_eeprom_spi;
		eeprom->opcode_bits = 8;
		eeprom->delay_usec = 1;
		if (eecd & E1000_EECD_ADDR_BITS) {
			eeprom->page_size = 32;
			eeprom->address_bits = 16;
		} else {
			eeprom->page_size = 8;
			eeprom->address_bits = 8;
		}
		eeprom->use_eerd = TRUE;
		eeprom->use_eewr = TRUE;
		if (em_is_onboard_nvm_eeprom(hw) == FALSE) {
			eeprom->type = em_eeprom_flash;
			eeprom->word_size = 2048;
			/*
			 * Ensure that the Autonomous FLASH update bit is
			 * cleared due to Flash update issue on parts which
			 * use a FLASH for NVM.
			 */
			eecd &= ~E1000_EECD_AUPDEN;
			E1000_WRITE_REG(hw, EECD, eecd);
		}
		if (em_get_flash_presence_i210(hw) == FALSE) {
			eeprom->type = em_eeprom_invm;
			eeprom->word_size = INVM_SIZE;
			eeprom->use_eerd = FALSE;
			eeprom->use_eewr = FALSE;
		}
		break;
	case em_80003es2lan:
		eeprom->type = em_eeprom_spi;
		eeprom->opcode_bits = 8;
		eeprom->delay_usec = 1;
		if (eecd & E1000_EECD_ADDR_BITS) {
			eeprom->page_size = 32;
			eeprom->address_bits = 16;
		} else {
			eeprom->page_size = 8;
			eeprom->address_bits = 8;
		}
		eeprom->use_eerd = TRUE;
		eeprom->use_eewr = FALSE;
		break;
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
	case em_pch_lpt:
		{
			int32_t		i = 0;
			uint32_t	flash_size = 
			    E1000_READ_ICH_FLASH_REG(hw, ICH_FLASH_GFPREG);
			eeprom->type = em_eeprom_ich8;
			eeprom->use_eerd = FALSE;
			eeprom->use_eewr = FALSE;
			eeprom->word_size = E1000_SHADOW_RAM_WORDS;
			/*
			 * Zero the shadow RAM structure. But don't load it
			 * from NVM so as to save time for driver init
			 */
			if (hw->eeprom_shadow_ram != NULL) {
				for (i = 0; i < E1000_SHADOW_RAM_WORDS; i++) {
					hw->eeprom_shadow_ram[i].modified = 
					    FALSE;
					hw->eeprom_shadow_ram[i].eeprom_word = 
					    0xFFFF;
				}
			}
			hw->flash_base_addr = (flash_size & 
			    ICH_GFPREG_BASE_MASK) * ICH_FLASH_SECTOR_SIZE;

			hw->flash_bank_size = ((flash_size >> 16) & 
			    ICH_GFPREG_BASE_MASK) + 1;
			hw->flash_bank_size -= (flash_size &
			    ICH_GFPREG_BASE_MASK);

			hw->flash_bank_size *= ICH_FLASH_SECTOR_SIZE;

			hw->flash_bank_size /= 2 * sizeof(uint16_t);

			break;
		}
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		{
			int32_t         i = 0;
			uint32_t        flash_size = EM_READ_REG(hw, 0xc /* STRAP */);

			eeprom->type = em_eeprom_ich8;
			eeprom->use_eerd = FALSE;
			eeprom->use_eewr = FALSE;
			eeprom->word_size = E1000_SHADOW_RAM_WORDS;
			/*
			 * Zero the shadow RAM structure. But don't load it
			 * from NVM so as to save time for driver init
			 */
			if (hw->eeprom_shadow_ram != NULL) {
				for (i = 0; i < E1000_SHADOW_RAM_WORDS; i++) {
					hw->eeprom_shadow_ram[i].modified = 
					    FALSE;
					hw->eeprom_shadow_ram[i].eeprom_word = 
					    0xFFFF;
				}
			}
			hw->flash_base_addr = 0;
			flash_size = ((flash_size >> 1) & 0x1f) + 1;
			flash_size *= 4096;
			hw->flash_bank_size = flash_size / 4;
		}
		break;
	default:
		break;
	}

	if (eeprom->type == em_eeprom_spi) {
		/*
		 * eeprom_size will be an enum [0..8] that maps to eeprom
		 * sizes 128B to 32KB (incremented by powers of 2).
		 */
		if (hw->mac_type <= em_82547_rev_2) {
			/* Set to default value for initial eeprom read. */
			eeprom->word_size = 64;
			ret_val = em_read_eeprom(hw, EEPROM_CFG, 1,
			    &eeprom_size);
			if (ret_val)
				return ret_val;
			eeprom_size = (eeprom_size & EEPROM_SIZE_MASK) >> 
			    EEPROM_SIZE_SHIFT;
			/*
			 * 256B eeprom size was not supported in earlier
			 * hardware, so we bump eeprom_size up one to ensure
			 * that "1" (which maps to 256B) is never the result
			 * used in the shifting logic below.
			 */
			if (eeprom_size)
				eeprom_size++;
		} else {
			eeprom_size = (uint16_t) (
			    (eecd & E1000_EECD_SIZE_EX_MASK) >>
			    E1000_EECD_SIZE_EX_SHIFT);
		}

		/* EEPROM access above 16k is unsupported */
		if (eeprom_size + EEPROM_WORD_SIZE_SHIFT >
		    EEPROM_WORD_SIZE_SHIFT_MAX) {
			eeprom->word_size = 1 << EEPROM_WORD_SIZE_SHIFT_MAX;
		} else {
			eeprom->word_size = 1 << 
			    (eeprom_size + EEPROM_WORD_SIZE_SHIFT);
		}
	}
	return ret_val;
}

static void
em_raise_ee_clk(struct em_hw *hw, uint32_t *eecd)
{
	/*
	 * Raise the clock input to the EEPROM (by setting the SK bit), and
	 * then wait <delay> microseconds.
	 */
	*eecd = *eecd | E1000_EECD_SK;
	E1000_WRITE_REG(hw, EECD, *eecd);
	E1000_WRITE_FLUSH(hw);
	usec_delay(hw->eeprom.delay_usec);
}

static void
em_lower_ee_clk(struct em_hw *hw, uint32_t *eecd)
{
	/*
	 * Lower the clock input to the EEPROM (by clearing the SK bit), and
	 * then wait 50 microseconds.
	 */
	*eecd = *eecd & ~E1000_EECD_SK;
	E1000_WRITE_REG(hw, EECD, *eecd);
	E1000_WRITE_FLUSH(hw);
	usec_delay(hw->eeprom.delay_usec);
}

static void
em_shift_out_ee_bits(struct em_hw *hw, uint16_t data, uint16_t count)
{
	struct em_eeprom_info *eeprom = &hw->eeprom;
	uint32_t eecd;
	uint32_t mask;
	/*
	 * We need to shift "count" bits out to the EEPROM. So, value in the
	 * "data" parameter will be shifted out to the EEPROM one bit at a
	 * time. In order to do this, "data" must be broken down into bits.
	 */
	mask = 0x01 << (count - 1);
	eecd = E1000_READ_REG(hw, EECD);
	if (eeprom->type == em_eeprom_microwire) {
		eecd &= ~E1000_EECD_DO;
	} else if (eeprom->type == em_eeprom_spi) {
		eecd |= E1000_EECD_DO;
	}
	do {
		/*
		 * A "1" is shifted out to the EEPROM by setting bit "DI" to
		 * a "1", and then raising and then lowering the clock (the
		 * SK bit controls the clock input to the EEPROM).  A "0" is
		 * shifted out to the EEPROM by setting "DI" to "0" and then
		 * raising and then lowering the clock.
		 */
		eecd &= ~E1000_EECD_DI;

		if (data & mask)
			eecd |= E1000_EECD_DI;

		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);

		usec_delay(eeprom->delay_usec);

		em_raise_ee_clk(hw, &eecd);
		em_lower_ee_clk(hw, &eecd);

		mask = mask >> 1;

	} while (mask);

	/* We leave the "DI" bit set to "0" when we leave this routine. */
	eecd &= ~E1000_EECD_DI;
	E1000_WRITE_REG(hw, EECD, eecd);
}

static uint16_t
em_shift_in_ee_bits(struct em_hw *hw, uint16_t count)
{
	uint32_t eecd;
	uint32_t i;
	uint16_t data;
	/*
	 * In order to read a register from the EEPROM, we need to shift
	 * 'count' bits in from the EEPROM. Bits are "shifted in" by raising
	 * the clock input to the EEPROM (setting the SK bit), and then
	 * reading the value of the "DO" bit.  During this "shifting in"
	 * process the "DI" bit should always be clear.
	 */

	eecd = E1000_READ_REG(hw, EECD);

	eecd &= ~(E1000_EECD_DO | E1000_EECD_DI);
	data = 0;

	for (i = 0; i < count; i++) {
		data = data << 1;
		em_raise_ee_clk(hw, &eecd);

		eecd = E1000_READ_REG(hw, EECD);

		eecd &= ~(E1000_EECD_DI);
		if (eecd & E1000_EECD_DO)
			data |= 1;

		em_lower_ee_clk(hw, &eecd);
	}

	return data;
}

static int32_t
em_acquire_eeprom(struct em_hw *hw)
{
	struct em_eeprom_info *eeprom = &hw->eeprom;
	uint32_t eecd, i = 0;
	DEBUGFUNC("em_acquire_eeprom");

	if (em_swfw_sync_acquire(hw, E1000_SWFW_EEP_SM))
		return -E1000_ERR_SWFW_SYNC;
	eecd = E1000_READ_REG(hw, EECD);

	if ((hw->mac_type != em_82573) && (hw->mac_type != em_82574)) {
		/* Request EEPROM Access */
		if (hw->mac_type > em_82544) {
			eecd |= E1000_EECD_REQ;
			E1000_WRITE_REG(hw, EECD, eecd);
			eecd = E1000_READ_REG(hw, EECD);
			while ((!(eecd & E1000_EECD_GNT)) &&
			    (i < E1000_EEPROM_GRANT_ATTEMPTS)) {
				i++;
				usec_delay(5);
				eecd = E1000_READ_REG(hw, EECD);
			}
			if (!(eecd & E1000_EECD_GNT)) {
				eecd &= ~E1000_EECD_REQ;
				E1000_WRITE_REG(hw, EECD, eecd);
				DEBUGOUT("Could not acquire EEPROM grant\n");
				em_swfw_sync_release(hw, E1000_SWFW_EEP_SM);
				return -E1000_ERR_EEPROM;
			}
		}
	}

	/* Setup EEPROM for Read/Write */
	if (eeprom->type == em_eeprom_microwire) {
		/* Clear SK and DI */
		eecd &= ~(E1000_EECD_DI | E1000_EECD_SK);
		E1000_WRITE_REG(hw, EECD, eecd);

		/* Set CS */
		eecd |= E1000_EECD_CS;
		E1000_WRITE_REG(hw, EECD, eecd);
	} else if (eeprom->type == em_eeprom_spi) {
		/* Clear SK and CS */
		eecd &= ~(E1000_EECD_CS | E1000_EECD_SK);
		E1000_WRITE_REG(hw, EECD, eecd);
		usec_delay(1);
	}
	return E1000_SUCCESS;
}

static void
em_standby_eeprom(struct em_hw *hw)
{
	struct em_eeprom_info *eeprom = &hw->eeprom;
	uint32_t eecd;
	eecd = E1000_READ_REG(hw, EECD);

	if (eeprom->type == em_eeprom_microwire) {
		eecd &= ~(E1000_EECD_CS | E1000_EECD_SK);
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(eeprom->delay_usec);

		/* Clock high */
		eecd |= E1000_EECD_SK;
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(eeprom->delay_usec);

		/* Select EEPROM */
		eecd |= E1000_EECD_CS;
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(eeprom->delay_usec);

		/* Clock low */
		eecd &= ~E1000_EECD_SK;
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(eeprom->delay_usec);
	} else if (eeprom->type == em_eeprom_spi) {
		/* Toggle CS to flush commands */
		eecd |= E1000_EECD_CS;
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(eeprom->delay_usec);
		eecd &= ~E1000_EECD_CS;
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(eeprom->delay_usec);
	}
}

static void
em_release_eeprom(struct em_hw *hw)
{
	uint32_t eecd;
	DEBUGFUNC("em_release_eeprom");

	eecd = E1000_READ_REG(hw, EECD);

	if (hw->eeprom.type == em_eeprom_spi) {
		eecd |= E1000_EECD_CS;	/* Pull CS high */
		eecd &= ~E1000_EECD_SK;	/* Lower SCK */

		E1000_WRITE_REG(hw, EECD, eecd);

		usec_delay(hw->eeprom.delay_usec);
	} else if (hw->eeprom.type == em_eeprom_microwire) {
		/* cleanup eeprom */

		/* CS on Microwire is active-high */
		eecd &= ~(E1000_EECD_CS | E1000_EECD_DI);

		E1000_WRITE_REG(hw, EECD, eecd);

		/* Rising edge of clock */
		eecd |= E1000_EECD_SK;
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(hw->eeprom.delay_usec);

		/* Falling edge of clock */
		eecd &= ~E1000_EECD_SK;
		E1000_WRITE_REG(hw, EECD, eecd);
		E1000_WRITE_FLUSH(hw);
		usec_delay(hw->eeprom.delay_usec);
	}
	/* Stop requesting EEPROM access */
	if (hw->mac_type > em_82544) {
		eecd &= ~E1000_EECD_REQ;
		E1000_WRITE_REG(hw, EECD, eecd);
	}
	em_swfw_sync_release(hw, E1000_SWFW_EEP_SM);
}

static int32_t
em_spi_eeprom_ready(struct em_hw *hw)
{
	uint16_t retry_count = 0;
	uint8_t  spi_stat_reg;
	DEBUGFUNC("em_spi_eeprom_ready");
	/*
	 * Read "Status Register" repeatedly until the LSB is cleared.  The
	 * EEPROM will signal that the command has been completed by clearing
	 * bit 0 of the internal status register.  If it's not cleared within
	 * 5 milliseconds, then error out.
	 */
	retry_count = 0;
	do {
		em_shift_out_ee_bits(hw, EEPROM_RDSR_OPCODE_SPI,
		    hw->eeprom.opcode_bits);
		spi_stat_reg = (uint8_t) em_shift_in_ee_bits(hw, 8);
		if (!(spi_stat_reg & EEPROM_STATUS_RDY_SPI))
			break;

		usec_delay(5);
		retry_count += 5;

		em_standby_eeprom(hw);
	} while (retry_count < EEPROM_MAX_RETRY_SPI);
	/*
	 * ATMEL SPI write time could vary from 0-20mSec on 3.3V devices (and
	 * only 0-5mSec on 5V devices)
	 */
	if (retry_count >= EEPROM_MAX_RETRY_SPI) {
		DEBUGOUT("SPI EEPROM Status error\n");
		return -E1000_ERR_EEPROM;
	}
	return E1000_SUCCESS;
}

static int32_t
em_read_eeprom(struct em_hw *hw, uint16_t offset, uint16_t words,
    uint16_t *data)
{
	struct em_eeprom_info *eeprom = &hw->eeprom;
	uint32_t i = 0;
	DEBUGFUNC("em_read_eeprom");

	/* If eeprom is not yet detected, do so now */
	if (eeprom->word_size == 0)
		em_init_eeprom_params(hw);
	/*
	 * A check for invalid values:  offset too large, too many words, and
	 * not enough words.
	 */
	if ((offset >= eeprom->word_size) || 
	    (words > eeprom->word_size - offset) ||
	    (words == 0)) {
		DEBUGOUT2("\"words\" parameter out of bounds. Words = %d,"
		    " size = %d\n", offset, eeprom->word_size);
		return -E1000_ERR_EEPROM;
	}
	/*
	 * EEPROM's that don't use EERD to read require us to bit-bang the
	 * SPI directly. In this case, we need to acquire the EEPROM so that
	 * FW or other port software does not interrupt.
	 */
	if (em_is_onboard_nvm_eeprom(hw) == TRUE &&
	    em_get_flash_presence_i210(hw) == TRUE &&
	    hw->eeprom.use_eerd == FALSE) {
		/* Prepare the EEPROM for bit-bang reading */
		if (em_acquire_eeprom(hw) != E1000_SUCCESS)
			return -E1000_ERR_EEPROM;
	}
	/* Eerd register EEPROM access requires no eeprom acquire/release */
	if (eeprom->use_eerd == TRUE)
		return em_read_eeprom_eerd(hw, offset, words, data);

	/* ICH EEPROM access is done via the ICH flash controller */
	if (eeprom->type == em_eeprom_ich8)
		return em_read_eeprom_ich8(hw, offset, words, data);

	/* Some i210/i211 have a special OTP chip */
	if (eeprom->type == em_eeprom_invm)
		return em_read_invm_i210(hw, offset, words, data);

	/*
	 * Set up the SPI or Microwire EEPROM for bit-bang reading.  We have
	 * acquired the EEPROM at this point, so any returns should release it
	 */
	if (eeprom->type == em_eeprom_spi) {
		uint16_t word_in;
		uint8_t  read_opcode = EEPROM_READ_OPCODE_SPI;
		if (em_spi_eeprom_ready(hw)) {
			em_release_eeprom(hw);
			return -E1000_ERR_EEPROM;
		}
		em_standby_eeprom(hw);
		/*
		 * Some SPI eeproms use the 8th address bit embedded in the
		 * opcode
		 */
		if ((eeprom->address_bits == 8) && (offset >= 128))
			read_opcode |= EEPROM_A8_OPCODE_SPI;

		/* Send the READ command (opcode + addr)  */
		em_shift_out_ee_bits(hw, read_opcode, eeprom->opcode_bits);
		em_shift_out_ee_bits(hw, (uint16_t) (offset * 2), 
		    eeprom->address_bits);
		/*
		 * Read the data.  The address of the eeprom internally
		 * increments with each byte (spi) being read, saving on the
		 * overhead of eeprom setup and tear-down.  The address
		 * counter will roll over if reading beyond the size of the
		 * eeprom, thus allowing the entire memory to be read
		 * starting from any offset.
		 */
		for (i = 0; i < words; i++) {
			word_in = em_shift_in_ee_bits(hw, 16);
			data[i] = (word_in >> 8) | (word_in << 8);
		}
	} else if (eeprom->type == em_eeprom_microwire) {
		for (i = 0; i < words; i++) {
			/* Send the READ command (opcode + addr)  */
			em_shift_out_ee_bits(hw, EEPROM_READ_OPCODE_MICROWIRE,
			    eeprom->opcode_bits);
			em_shift_out_ee_bits(hw, (uint16_t) (offset + i),
			    eeprom->address_bits);
			/*
			 * Read the data.  For microwire, each word requires
			 * the overhead of eeprom setup and tear-down.
			 */
			data[i] = em_shift_in_ee_bits(hw, 16);
			em_standby_eeprom(hw);
		}
	}
	/* End this read operation */
	em_release_eeprom(hw);

	return E1000_SUCCESS;
}

static int32_t
em_read_eeprom_eerd(struct em_hw *hw, uint16_t offset, uint16_t words,
    uint16_t *data)
{
	uint32_t i, eerd = 0;
	int32_t  error = 0;
	for (i = 0; i < words; i++) {
		eerd = ((offset + i) << E1000_EEPROM_RW_ADDR_SHIFT) +
		    E1000_EEPROM_RW_REG_START;

		E1000_WRITE_REG(hw, EERD, eerd);
		error = em_poll_eerd_eewr_done(hw, E1000_EEPROM_POLL_READ);

		if (error) {
			break;
		}
		data[i] = (E1000_READ_REG(hw, EERD) >> 
		    E1000_EEPROM_RW_REG_DATA);

	}

	return error;
}

static int32_t
em_poll_eerd_eewr_done(struct em_hw *hw, int eerd)
{
	uint32_t attempts = 100000;
	uint32_t i, reg = 0;
	int32_t  done = E1000_ERR_EEPROM;
	for (i = 0; i < attempts; i++) {
		if (eerd == E1000_EEPROM_POLL_READ)
			reg = E1000_READ_REG(hw, EERD);
		else
			reg = E1000_READ_REG(hw, EEWR);

		if (reg & E1000_EEPROM_RW_REG_DONE) {
			done = E1000_SUCCESS;
			break;
		}
		usec_delay(5);
	}

	return done;
}

static boolean_t
em_is_onboard_nvm_eeprom(struct em_hw *hw)
{
	uint32_t eecd = 0;
	DEBUGFUNC("em_is_onboard_nvm_eeprom");

	if (IS_ICH8(hw->mac_type))
		return FALSE;

	if ((hw->mac_type == em_82573) || (hw->mac_type == em_82574)) {
		eecd = E1000_READ_REG(hw, EECD);

		/* Isolate bits 15 & 16 */
		eecd = ((eecd >> 15) & 0x03);

		/* If both bits are set, device is Flash type */
		if (eecd == 0x03) {
			return FALSE;
		}
	}
	return TRUE;
}

static boolean_t
em_get_flash_presence_i210(struct em_hw *hw)
{
	uint32_t eecd;
	DEBUGFUNC("em_get_flash_presence_i210");

	if (hw->mac_type != em_i210)
		return TRUE;

	eecd = E1000_READ_REG(hw, EECD);

	if (eecd & E1000_EECD_FLUPD)
		return TRUE;

	return FALSE;
}

static int32_t
em_validate_eeprom_checksum(struct em_hw *hw)
{
	uint16_t checksum = 0;
	uint16_t i, eeprom_data;
	uint16_t checksum_reg;
	DEBUGFUNC("em_validate_eeprom_checksum");

	checksum_reg = hw->mac_type != em_icp_xxxx ? 
	    EEPROM_CHECKSUM_REG : 
	    EEPROM_CHECKSUM_REG_ICP_xxxx;

	if (((hw->mac_type == em_82573) || (hw->mac_type == em_82574)) &&
	    (em_is_onboard_nvm_eeprom(hw) == FALSE)) {
		/*
		 * Check bit 4 of word 10h.  If it is 0, firmware is done
		 * updating 10h-12h.  Checksum may need to be fixed.
		 */
		em_read_eeprom(hw, 0x10, 1, &eeprom_data);
		if ((eeprom_data & 0x10) == 0) {
			/*
			 * Read 0x23 and check bit 15.  This bit is a 1 when
			 * the checksum has already been fixed.  If the
			 * checksum is still wrong and this bit is a 1, we
			 * need to return bad checksum.  Otherwise, we need
			 * to set this bit to a 1 and update the checksum.
			 */
			em_read_eeprom(hw, 0x23, 1, &eeprom_data);
			if ((eeprom_data & 0x8000) == 0) {
				eeprom_data |= 0x8000;
				em_write_eeprom(hw, 0x23, 1, &eeprom_data);
				em_update_eeprom_checksum(hw);
			}
		}
	}
	if (IS_ICH8(hw->mac_type)) {
		uint16_t word;
		uint16_t valid_csum_mask;
		
		/*
		 * Drivers must allocate the shadow ram structure for the
		 * EEPROM checksum to be updated.  Otherwise, this bit as
		 * well as the checksum must both be set correctly for this
		 * validation to pass.
		 */
		switch (hw->mac_type) {
		case em_pch_lpt:
		case em_pch_spt:
		case em_pch_cnp:
		case em_pch_tgp:
		case em_pch_adp:
		case em_pch_mtp:
		case em_pch_ptp:
			word = EEPROM_COMPAT;
			valid_csum_mask = EEPROM_COMPAT_VALID_CSUM;
			break;
		default:
			word = EEPROM_FUTURE_INIT_WORD1;
			valid_csum_mask = EEPROM_FUTURE_INIT_WORD1_VALID_CSUM;
			break;
		}
		em_read_eeprom(hw, word, 1, &eeprom_data);
		if ((eeprom_data & valid_csum_mask) == 0) {
			eeprom_data |= valid_csum_mask;
			em_write_eeprom(hw, word, 1, &eeprom_data);
			em_update_eeprom_checksum(hw);
		}
	}
	for (i = 0; i < (checksum_reg + 1); i++) {
		if (em_read_eeprom(hw, i, 1, &eeprom_data) < 0) {
			DEBUGOUT("EEPROM Read Error\n");
			return -E1000_ERR_EEPROM;
		}
		checksum += eeprom_data;
	}

	if (checksum == (uint16_t) EEPROM_SUM)
		return E1000_SUCCESS;
	else {
		DEBUGOUT("EEPROM Checksum Invalid\n");
		return -E1000_ERR_EEPROM;
	}
}

static int32_t
em_update_eeprom_checksum(struct em_hw *hw)
{
	/* Runix: в память карты не пишем */
	return E1000_SUCCESS;
}

static int32_t
em_write_eeprom(struct em_hw *hw, uint16_t offset, uint16_t words,
    uint16_t *data)
{
	/* Runix: в память карты не пишем */
	return E1000_SUCCESS;
}

static int32_t
em_read_part_num(struct em_hw *hw, uint32_t *part_num)
{
	uint16_t offset = EEPROM_PBA_BYTE_1;
	uint16_t eeprom_data;
	DEBUGFUNC("em_read_part_num");

	/* Get word 0 from EEPROM */
	if (em_read_eeprom(hw, offset, 1, &eeprom_data) < 0) {
		DEBUGOUT("EEPROM Read Error\n");
		return -E1000_ERR_EEPROM;
	}
	/* Save word 0 in upper half of part_num */
	*part_num = (uint32_t)eeprom_data << 16;

	/* Get word 1 from EEPROM */
	if (em_read_eeprom(hw, ++offset, 1, &eeprom_data) < 0) {
		DEBUGOUT("EEPROM Read Error\n");
		return -E1000_ERR_EEPROM;
	}
	/* Save word 1 in lower half of part_num */
	*part_num |= eeprom_data;

	return E1000_SUCCESS;
}

static int32_t
em_read_mac_addr(struct em_hw *hw)
{
	uint16_t offset;
	uint16_t eeprom_data, i;
	uint16_t ia_base_addr = 0;
	DEBUGFUNC("em_read_mac_addr");

	if (hw->mac_type == em_icp_xxxx) {
		ia_base_addr = (uint16_t)
		EEPROM_IA_START_ICP_xxxx(hw->icp_xxxx_port_num);
	} else if (hw->mac_type == em_82580 || hw->mac_type == em_i350) {
		ia_base_addr = NVM_82580_LAN_FUNC_OFFSET(hw->bus_func);
	}
	for (i = 0; i < NODE_ADDRESS_SIZE; i += 2) {
		offset = i >> 1;
		if (em_read_eeprom(hw, offset + ia_base_addr, 1, &eeprom_data)
		    < 0) {
			DEBUGOUT("EEPROM Read Error\n");
			return -E1000_ERR_EEPROM;
		}
		hw->perm_mac_addr[i] = (uint8_t) (eeprom_data & 0x00FF);
		hw->perm_mac_addr[i + 1] = (uint8_t) (eeprom_data >> 8);
	}

	switch (hw->mac_type) {
	default:
		break;
	case em_82546:
	case em_82546_rev_3:
	case em_82571:
	case em_82575:
	case em_82576:
	case em_80003es2lan:
		if (E1000_READ_REG(hw, STATUS) & E1000_STATUS_FUNC_1)
			hw->perm_mac_addr[5] ^= 0x01;
		break;
	}

	for (i = 0; i < NODE_ADDRESS_SIZE; i++)
		hw->mac_addr[i] = hw->perm_mac_addr[i];
	return E1000_SUCCESS;
}

static int32_t
em_phy_no_cable_workaround(struct em_hw *hw) {
	int32_t ret_val, dft_ret_val;
	uint32_t mac_reg;
	uint16_t data, phy_reg;

	/* disable Rx path while enabling workaround */
	em_read_phy_reg(hw, I2_DFT_CTRL, &phy_reg);
	ret_val = em_write_phy_reg(hw, I2_DFT_CTRL, phy_reg | (1 << 14));
	if (ret_val)
		return ret_val;

	/* Write MAC register values back to h/w defaults */
	mac_reg = E1000_READ_REG(hw, FFLT_DBG);
	mac_reg &= ~(0xF << 14);
	E1000_WRITE_REG(hw, FFLT_DBG, mac_reg);

	mac_reg = E1000_READ_REG(hw, RCTL);
	mac_reg &= ~E1000_RCTL_SECRC;
	E1000_WRITE_REG(hw, RCTL, mac_reg);

	ret_val = em_read_kmrn_reg(hw, E1000_KUMCTRLSTA_OFFSET_CTRL, &data);
	if (ret_val)
		goto out;
	ret_val = em_write_kmrn_reg(hw, E1000_KUMCTRLSTA_OFFSET_CTRL,
	    data & ~(1 << 0));
	if (ret_val)
		goto out;

	ret_val = em_read_kmrn_reg(hw, E1000_KUMCTRLSTA_OFFSET_HD_CTRL, &data);
	if (ret_val)
		goto out;

	data &= ~(0xF << 8);
	data |= (0xB << 8);
	ret_val = em_write_kmrn_reg(hw, E1000_KUMCTRLSTA_OFFSET_HD_CTRL, data);
	if (ret_val)
		goto out;

	/* Write PHY register values back to h/w defaults */
	em_read_phy_reg(hw, I2_SMBUS_CTRL, &data);
	data &= ~(0x7F << 5);
	ret_val = em_write_phy_reg(hw, I2_SMBUS_CTRL, data);
	if (ret_val)
		goto out;

	em_read_phy_reg(hw, I2_MODE_CTRL, &data);
	data |= (1 << 13);
	ret_val = em_write_phy_reg(hw, I2_MODE_CTRL, data);
	if (ret_val)
		goto out;

	/*
	 * 776.20 and 776.23 are not documented in
	 * i217-ethernet-controller-datasheet.pdf...
	 */
	em_read_phy_reg(hw, PHY_REG(776, 20), &data);
	data &= ~(0x3FF << 2);
	data |= (0x8 << 2);
	ret_val = em_write_phy_reg(hw, PHY_REG(776, 20), data);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, PHY_REG(776, 23), 0x7E00);
	if (ret_val)
		goto out;

	em_read_phy_reg(hw, I2_PCIE_POWER_CTRL, &data);
	ret_val = em_write_phy_reg(hw, I2_PCIE_POWER_CTRL, data & ~(1 << 10));
	if (ret_val)
		goto out;

out:
	/* re-enable Rx path after enabling workaround */
	dft_ret_val = em_write_phy_reg(hw, I2_DFT_CTRL, phy_reg & ~(1 << 14));
	if (ret_val)
		return ret_val;
	else
		return dft_ret_val;
}

static void
em_init_rx_addrs(struct em_hw *hw)
{
	uint32_t i;
	uint32_t rar_num;
	DEBUGFUNC("em_init_rx_addrs");

	if (hw->mac_type >= em_pch2lan)
		if (em_phy_no_cable_workaround(hw))
			printf(" ...failed to apply em_phy_no_cable_"
			    "workaround.\n");

	/* Setup the receive address. */
	DEBUGOUT("Programming MAC Address into RAR[0]\n");

	em_rar_set(hw, hw->mac_addr, 0);

	rar_num = E1000_RAR_ENTRIES;
	/*
	 * Reserve a spot for the Locally Administered Address to work around
	 * an 82571 issue in which a reset on one port will reload the MAC on
	 * the other port.
	 */
	if ((hw->mac_type == em_82571) && (hw->laa_is_present == TRUE))
		rar_num -= 1;
	if (IS_ICH8(hw->mac_type))
		rar_num = E1000_RAR_ENTRIES_ICH8LAN;
	if (hw->mac_type == em_ich8lan)
		rar_num -= 1;
	if (hw->mac_type == em_82580)
		rar_num = E1000_RAR_ENTRIES_82580;
	if (hw->mac_type == em_i210)
		rar_num = E1000_RAR_ENTRIES_82575;
	if (hw->mac_type == em_i350)
		rar_num = E1000_RAR_ENTRIES_I350;

	/* Zero out the other 15 receive addresses. */
	DEBUGOUT("Clearing RAR[1-15]\n");
	for (i = 1; i < rar_num; i++) {
		E1000_WRITE_REG_ARRAY(hw, RA, (i << 1), 0);
		E1000_WRITE_FLUSH(hw);
		E1000_WRITE_REG_ARRAY(hw, RA, ((i << 1) + 1), 0);
		E1000_WRITE_FLUSH(hw);
	}
}

static void
em_rar_set(struct em_hw *hw, uint8_t *addr, uint32_t index)
{
	uint32_t rar_low, rar_high;
	/*
	 * HW expects these in little endian so we reverse the byte order
	 * from network order (big endian) to little endian
	 */
	rar_low = ((uint32_t) addr[0] | ((uint32_t) addr[1] << 8) |
	    ((uint32_t) addr[2] << 16) | ((uint32_t) addr[3] << 24));
	rar_high = ((uint32_t) addr[4] | ((uint32_t) addr[5] << 8));
	/*
	 * Disable Rx and flush all Rx frames before enabling RSS to avoid Rx
	 * unit hang.
	 *
	 * Description: If there are any Rx frames queued up or otherwise
	 * present in the HW before RSS is enabled, and then we enable RSS,
	 * the HW Rx unit will hang.  To work around this issue, we have to
	 * disable receives and flush out all Rx frames before we enable RSS.
	 * To do so, we modify we redirect all Rx traffic to manageability
	 * and then reset the HW. This flushes away Rx frames, and (since the
	 * redirections to manageability persists across resets) keeps new
	 * ones from coming in while we work.  Then, we clear the Address
	 * Valid AV bit for all MAC addresses and undo the re-direction to
	 * manageability. Now, frames are coming in again, but the MAC won't
	 * accept them, so far so good.  We now proceed to initialize RSS (if
	 * necessary) and configure the Rx unit.  Last, we re-enable the AV
	 * bits and continue on our merry way.
	 */
	switch (hw->mac_type) {
	case em_82571:
	case em_82572:
	case em_80003es2lan:
		if (hw->leave_av_bit_off == TRUE)
			break;
	default:
		/* Indicate to hardware the Address is Valid. */
		rar_high |= E1000_RAH_AV;
		break;
	}

	E1000_WRITE_REG_ARRAY(hw, RA, (index << 1), rar_low);
	E1000_WRITE_FLUSH(hw);
	E1000_WRITE_REG_ARRAY(hw, RA, ((index << 1) + 1), rar_high);
	E1000_WRITE_FLUSH(hw);
}

static void
em_clear_vfta(struct em_hw *hw)
{
	uint32_t offset;
	uint32_t vfta_value = 0;
	uint32_t vfta_offset = 0;
	uint32_t vfta_bit_in_reg = 0;
	if (IS_ICH8(hw->mac_type))
		return;

	if ((hw->mac_type == em_82573) || (hw->mac_type == em_82574)) {
		if (hw->mng_cookie.vlan_id != 0) {
			/*
			 * The VFTA is a 4096b bit-field, each identifying a
			 * single VLAN ID.  The following operations
			 * determine which 32b entry (i.e. offset) into the
			 * array we want to set the VLAN ID (i.e. bit) of the
			 * manageability unit.
			 */
			vfta_offset = (hw->mng_cookie.vlan_id >>
			    E1000_VFTA_ENTRY_SHIFT) & E1000_VFTA_ENTRY_MASK;

			vfta_bit_in_reg = 1 << (hw->mng_cookie.vlan_id &
			    E1000_VFTA_ENTRY_BIT_SHIFT_MASK);
		}
	}
	for (offset = 0; offset < E1000_VLAN_FILTER_TBL_SIZE; offset++) {
		/*
		 * If the offset we want to clear is the same offset of the
		 * manageability VLAN ID, then clear all bits except that of
		 * the manageability unit
		 */
		vfta_value = (offset == vfta_offset) ? vfta_bit_in_reg : 0;
		E1000_WRITE_REG_ARRAY(hw, VFTA, offset, vfta_value);
		E1000_WRITE_FLUSH(hw);
	}
}

static void
em_clear_vfta_i350(struct em_hw *hw)
{
	uint32_t offset;
	int i;
	
	for (offset = 0; offset < E1000_VLAN_FILTER_TBL_SIZE; offset++) {
		for (i = 0; i < 10; i++)
			E1000_WRITE_REG_ARRAY(hw, VFTA, offset, 0);
		E1000_WRITE_FLUSH(hw);
	}
}

static int32_t
em_id_led_init(struct em_hw *hw)
{
	uint32_t       ledctl;
	const uint32_t ledctl_mask = 0x000000FF;
	const uint32_t ledctl_on = E1000_LEDCTL_MODE_LED_ON;
	const uint32_t ledctl_off = E1000_LEDCTL_MODE_LED_OFF;
	uint16_t       eeprom_data, i, temp;
	const uint16_t led_mask = 0x0F;
	DEBUGFUNC("em_id_led_init");

	if (hw->mac_type < em_82540 || hw->mac_type == em_icp_xxxx) {
		/* Nothing to do */
		return E1000_SUCCESS;
	}
	ledctl = E1000_READ_REG(hw, LEDCTL);
	hw->ledctl_default = ledctl;
	hw->ledctl_mode1 = hw->ledctl_default;
	hw->ledctl_mode2 = hw->ledctl_default;

	if (em_read_eeprom(hw, EEPROM_ID_LED_SETTINGS, 1, &eeprom_data) < 0) {
		DEBUGOUT("EEPROM Read Error\n");
		return -E1000_ERR_EEPROM;
	}
	if ((hw->mac_type == em_82573) &&
	    (eeprom_data == ID_LED_RESERVED_82573))
		eeprom_data = ID_LED_DEFAULT_82573;
	else if ((eeprom_data == ID_LED_RESERVED_0000) ||
	    (eeprom_data == ID_LED_RESERVED_FFFF)) {
		if (hw->mac_type == em_ich8lan ||
		    hw->mac_type == em_ich9lan ||
		    hw->mac_type == em_ich10lan) // XXX
			eeprom_data = ID_LED_DEFAULT_ICH8LAN;
		else
			eeprom_data = ID_LED_DEFAULT;
	}
	for (i = 0; i < 4; i++) {
		temp = (eeprom_data >> (i << 2)) & led_mask;
		switch (temp) {
		case ID_LED_ON1_DEF2:
		case ID_LED_ON1_ON2:
		case ID_LED_ON1_OFF2:
			hw->ledctl_mode1 &= ~(ledctl_mask << (i << 3));
			hw->ledctl_mode1 |= ledctl_on << (i << 3);
			break;
		case ID_LED_OFF1_DEF2:
		case ID_LED_OFF1_ON2:
		case ID_LED_OFF1_OFF2:
			hw->ledctl_mode1 &= ~(ledctl_mask << (i << 3));
			hw->ledctl_mode1 |= ledctl_off << (i << 3);
			break;
		default:
			/* Do nothing */
			break;
		}
		switch (temp) {
		case ID_LED_DEF1_ON2:
		case ID_LED_ON1_ON2:
		case ID_LED_OFF1_ON2:
			hw->ledctl_mode2 &= ~(ledctl_mask << (i << 3));
			hw->ledctl_mode2 |= ledctl_on << (i << 3);
			break;
		case ID_LED_DEF1_OFF2:
		case ID_LED_ON1_OFF2:
		case ID_LED_OFF1_OFF2:
			hw->ledctl_mode2 &= ~(ledctl_mask << (i << 3));
			hw->ledctl_mode2 |= ledctl_off << (i << 3);
			break;
		default:
			/* Do nothing */
			break;
		}
	}
	return E1000_SUCCESS;
}

static void
em_clear_hw_cntrs(struct em_hw *hw)
{
	volatile uint32_t temp;
	temp = E1000_READ_REG(hw, CRCERRS);
	temp = E1000_READ_REG(hw, SYMERRS);
	temp = E1000_READ_REG(hw, MPC);
	temp = E1000_READ_REG(hw, SCC);
	temp = E1000_READ_REG(hw, ECOL);
	temp = E1000_READ_REG(hw, MCC);
	temp = E1000_READ_REG(hw, LATECOL);
	temp = E1000_READ_REG(hw, COLC);
	temp = E1000_READ_REG(hw, DC);
	temp = E1000_READ_REG(hw, SEC);
	temp = E1000_READ_REG(hw, RLEC);
	temp = E1000_READ_REG(hw, XONRXC);
	temp = E1000_READ_REG(hw, XONTXC);
	temp = E1000_READ_REG(hw, XOFFRXC);
	temp = E1000_READ_REG(hw, XOFFTXC);
	temp = E1000_READ_REG(hw, FCRUC);

	if (!IS_ICH8(hw->mac_type)) {
		temp = E1000_READ_REG(hw, PRC64);
		temp = E1000_READ_REG(hw, PRC127);
		temp = E1000_READ_REG(hw, PRC255);
		temp = E1000_READ_REG(hw, PRC511);
		temp = E1000_READ_REG(hw, PRC1023);
		temp = E1000_READ_REG(hw, PRC1522);
	}
	temp = E1000_READ_REG(hw, GPRC);
	temp = E1000_READ_REG(hw, BPRC);
	temp = E1000_READ_REG(hw, MPRC);
	temp = E1000_READ_REG(hw, GPTC);
	temp = E1000_READ_REG(hw, GORCL);
	temp = E1000_READ_REG(hw, GORCH);
	temp = E1000_READ_REG(hw, GOTCL);
	temp = E1000_READ_REG(hw, GOTCH);
	temp = E1000_READ_REG(hw, RNBC);
	temp = E1000_READ_REG(hw, RUC);
	temp = E1000_READ_REG(hw, RFC);
	temp = E1000_READ_REG(hw, ROC);
	temp = E1000_READ_REG(hw, RJC);
	temp = E1000_READ_REG(hw, TORL);
	temp = E1000_READ_REG(hw, TORH);
	temp = E1000_READ_REG(hw, TOTL);
	temp = E1000_READ_REG(hw, TOTH);
	temp = E1000_READ_REG(hw, TPR);
	temp = E1000_READ_REG(hw, TPT);

	if (!IS_ICH8(hw->mac_type)) {
		temp = E1000_READ_REG(hw, PTC64);
		temp = E1000_READ_REG(hw, PTC127);
		temp = E1000_READ_REG(hw, PTC255);
		temp = E1000_READ_REG(hw, PTC511);
		temp = E1000_READ_REG(hw, PTC1023);
		temp = E1000_READ_REG(hw, PTC1522);
	}
	temp = E1000_READ_REG(hw, MPTC);
	temp = E1000_READ_REG(hw, BPTC);

	if (hw->mac_type < em_82543)
		return;

	temp = E1000_READ_REG(hw, ALGNERRC);
	temp = E1000_READ_REG(hw, RXERRC);
	temp = E1000_READ_REG(hw, TNCRS);
	temp = E1000_READ_REG(hw, CEXTERR);
	temp = E1000_READ_REG(hw, TSCTC);
	temp = E1000_READ_REG(hw, TSCTFC);

	if (hw->mac_type <= em_82544
	    || hw->mac_type == em_icp_xxxx)
		return;

	temp = E1000_READ_REG(hw, MGTPRC);
	temp = E1000_READ_REG(hw, MGTPDC);
	temp = E1000_READ_REG(hw, MGTPTC);

	if (hw->mac_type <= em_82547_rev_2)
		return;

	temp = E1000_READ_REG(hw, IAC);
	temp = E1000_READ_REG(hw, ICRXOC);

	if (hw->phy_type == em_phy_82577 ||
	    hw->phy_type == em_phy_82578 ||
	    hw->phy_type == em_phy_82579 ||
	    hw->phy_type == em_phy_i217) {
		uint16_t phy_data;

		em_read_phy_reg(hw, HV_SCC_UPPER, &phy_data);
		em_read_phy_reg(hw, HV_SCC_LOWER, &phy_data);
		em_read_phy_reg(hw, HV_ECOL_UPPER, &phy_data);
		em_read_phy_reg(hw, HV_ECOL_LOWER, &phy_data);
		em_read_phy_reg(hw, HV_MCC_UPPER, &phy_data);
		em_read_phy_reg(hw, HV_MCC_LOWER, &phy_data);
		em_read_phy_reg(hw, HV_LATECOL_UPPER, &phy_data);
		em_read_phy_reg(hw, HV_LATECOL_LOWER, &phy_data);
		em_read_phy_reg(hw, HV_COLC_UPPER, &phy_data);
		em_read_phy_reg(hw, HV_COLC_LOWER, &phy_data);
		em_read_phy_reg(hw, HV_DC_UPPER, &phy_data);
		em_read_phy_reg(hw, HV_DC_LOWER, &phy_data);
		em_read_phy_reg(hw, HV_TNCRS_UPPER, &phy_data);
		em_read_phy_reg(hw, HV_TNCRS_LOWER, &phy_data);
	}

	if (hw->mac_type >= em_ich8lan)
		return;

	temp = E1000_READ_REG(hw, ICRXPTC);
	temp = E1000_READ_REG(hw, ICRXATC);
	temp = E1000_READ_REG(hw, ICTXPTC);
	temp = E1000_READ_REG(hw, ICTXATC);
	temp = E1000_READ_REG(hw, ICTXQEC);
	temp = E1000_READ_REG(hw, ICTXQMTC);
	temp = E1000_READ_REG(hw, ICRXDMTC);
}

static void
em_get_bus_info(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t pci_ex_link_status;
	uint32_t status;
	switch (hw->mac_type) {
	case em_82542_rev2_0:
	case em_82542_rev2_1:
		hw->bus_type = em_bus_type_unknown;
		hw->bus_speed = em_bus_speed_unknown;
		hw->bus_width = em_bus_width_unknown;
		break;
	case em_icp_xxxx:
		hw->bus_type = em_bus_type_cpp;
		hw->bus_speed = em_bus_speed_unknown;
		hw->bus_width = em_bus_width_unknown;
		break;
	case em_82571:
	case em_82572:
	case em_82573:
	case em_82574:
	case em_82575:
	case em_82576:
	case em_82580:
	case em_80003es2lan:
	case em_i210:
	case em_i350:
		hw->bus_type = em_bus_type_pci_express;
		hw->bus_speed = em_bus_speed_2500;
		ret_val = em_read_pcie_cap_reg(hw, PCI_EX_LINK_STATUS,
		    &pci_ex_link_status);
		if (ret_val)
			hw->bus_width = em_bus_width_unknown;
		else
			hw->bus_width = (pci_ex_link_status & 
			    PCI_EX_LINK_WIDTH_MASK) >> PCI_EX_LINK_WIDTH_SHIFT;
		break;
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
	case em_pch_lpt:
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		hw->bus_type = em_bus_type_pci_express;
		hw->bus_speed = em_bus_speed_2500;
		hw->bus_width = em_bus_width_pciex_1;
		break;
	default:
		status = E1000_READ_REG(hw, STATUS);
		hw->bus_type = (status & E1000_STATUS_PCIX_MODE) ?
		    em_bus_type_pcix : em_bus_type_pci;

		if (hw->device_id == E1000_DEV_ID_82546EB_QUAD_COPPER) {
			hw->bus_speed = (hw->bus_type == em_bus_type_pci) ?
			    em_bus_speed_66 : em_bus_speed_120;
		} else if (hw->bus_type == em_bus_type_pci) {
			hw->bus_speed = (status & E1000_STATUS_PCI66) ?
			    em_bus_speed_66 : em_bus_speed_33;
		} else {
			switch (status & E1000_STATUS_PCIX_SPEED) {
			case E1000_STATUS_PCIX_SPEED_66:
				hw->bus_speed = em_bus_speed_66;
				break;
			case E1000_STATUS_PCIX_SPEED_100:
				hw->bus_speed = em_bus_speed_100;
				break;
			case E1000_STATUS_PCIX_SPEED_133:
				hw->bus_speed = em_bus_speed_133;
				break;
			default:
				hw->bus_speed = em_bus_speed_reserved;
				break;
			}
		}
		hw->bus_width = (status & E1000_STATUS_BUS64) ?
		    em_bus_width_64 : em_bus_width_32;
		break;
	}
}

static void
em_write_reg_io(struct em_hw *hw, uint32_t offset, uint32_t value)
{
	unsigned long io_addr = hw->io_base;
	unsigned long io_data = hw->io_base + 4;
	em_io_write(hw, io_addr, offset);
	em_io_write(hw, io_data, value);
}

static int32_t
em_get_cable_length(struct em_hw *hw, uint16_t *min_length,
    uint16_t *max_length)
{
	int32_t  ret_val;
	uint16_t agc_value = 0;
	uint16_t i, phy_data;
	uint16_t cable_length;
	DEBUGFUNC("em_get_cable_length");

	*min_length = *max_length = 0;

	/* Use old method for Phy older than IGP */
	if (hw->phy_type == em_phy_m88 ||
	    hw->phy_type == em_phy_oem ||
	    hw->phy_type == em_phy_82578) {

		ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_STATUS,
		    &phy_data);
		if (ret_val)
			return ret_val;
		cable_length = (phy_data & M88E1000_PSSR_CABLE_LENGTH) >>
		    M88E1000_PSSR_CABLE_LENGTH_SHIFT;

		/* Convert the enum value to ranged values */
		switch (cable_length) {
		case em_cable_length_50:
			*min_length = 0;
			*max_length = em_igp_cable_length_50;
			break;
		case em_cable_length_50_80:
			*min_length = em_igp_cable_length_50;
			*max_length = em_igp_cable_length_80;
			break;
		case em_cable_length_80_110:
			*min_length = em_igp_cable_length_80;
			*max_length = em_igp_cable_length_110;
			break;
		case em_cable_length_110_140:
			*min_length = em_igp_cable_length_110;
			*max_length = em_igp_cable_length_140;
			break;
		case em_cable_length_140:
			*min_length = em_igp_cable_length_140;
			*max_length = em_igp_cable_length_170;
			break;
		default:
			return -E1000_ERR_PHY;
			break;
		}
	} else if (hw->phy_type == em_phy_rtl8211) {
		/* no cable length info on RTL8211, fake */
		*min_length = 0;
		*max_length = em_igp_cable_length_50;
	} else if (hw->phy_type == em_phy_gg82563) {
		ret_val = em_read_phy_reg(hw, GG82563_PHY_DSP_DISTANCE,
		    &phy_data);
		if (ret_val)
			return ret_val;
		cable_length = phy_data & GG82563_DSPD_CABLE_LENGTH;

		switch (cable_length) {
		case em_gg_cable_length_60:
			*min_length = 0;
			*max_length = em_igp_cable_length_60;
			break;
		case em_gg_cable_length_60_115:
			*min_length = em_igp_cable_length_60;
			*max_length = em_igp_cable_length_115;
			break;
		case em_gg_cable_length_115_150:
			*min_length = em_igp_cable_length_115;
			*max_length = em_igp_cable_length_150;
			break;
		case em_gg_cable_length_150:
			*min_length = em_igp_cable_length_150;
			*max_length = em_igp_cable_length_180;
			break;
		default:
			return -E1000_ERR_PHY;
			break;
		}
	} else if (hw->phy_type == em_phy_igp) {	/* For IGP PHY */
		uint16_t        cur_agc_value;
		uint16_t        min_agc_value = 
		    IGP01E1000_AGC_LENGTH_TABLE_SIZE;
		uint16_t        agc_reg_array[IGP01E1000_PHY_CHANNEL_NUM] =
		    {IGP01E1000_PHY_AGC_A, IGP01E1000_PHY_AGC_B,
		    IGP01E1000_PHY_AGC_C, IGP01E1000_PHY_AGC_D};

		/* Read the AGC registers for all channels */
		for (i = 0; i < IGP01E1000_PHY_CHANNEL_NUM; i++) {
			ret_val = em_read_phy_reg(hw, agc_reg_array[i], 
			    &phy_data);
			if (ret_val)
				return ret_val;

			cur_agc_value = phy_data >>
			    IGP01E1000_AGC_LENGTH_SHIFT;

			/* Value bound check. */
			if ((cur_agc_value >= 
			    IGP01E1000_AGC_LENGTH_TABLE_SIZE - 1) ||
			    (cur_agc_value == 0))
				return -E1000_ERR_PHY;

			agc_value += cur_agc_value;

			/* Update minimal AGC value. */
			if (min_agc_value > cur_agc_value)
				min_agc_value = cur_agc_value;
		}

		/* Remove the minimal AGC result for length < 50m */
		if (agc_value < IGP01E1000_PHY_CHANNEL_NUM * 
		    em_igp_cable_length_50) {
			agc_value -= min_agc_value;

			/*
			 * Get the average length of the remaining 3 channels
			 */
			agc_value /= (IGP01E1000_PHY_CHANNEL_NUM - 1);
		} else {
			/* Get the average length of all the 4 channels. */
			agc_value /= IGP01E1000_PHY_CHANNEL_NUM;
		}

		/* Set the range of the calculated length. */
		*min_length = ((em_igp_cable_length_table[agc_value] -
		    IGP01E1000_AGC_RANGE) > 0) ?
		    (em_igp_cable_length_table[agc_value] -
		    IGP01E1000_AGC_RANGE) : 0;
		*max_length = em_igp_cable_length_table[agc_value] +
		    IGP01E1000_AGC_RANGE;
	} else if (hw->phy_type == em_phy_igp_2 ||
	    hw->phy_type == em_phy_igp_3) {
		uint16_t cur_agc_index, max_agc_index = 0;
		uint16_t min_agc_index = IGP02E1000_AGC_LENGTH_TABLE_SIZE - 1;
		uint16_t agc_reg_array[IGP02E1000_PHY_CHANNEL_NUM] =
		    {IGP02E1000_PHY_AGC_A, IGP02E1000_PHY_AGC_B,
		    IGP02E1000_PHY_AGC_C, IGP02E1000_PHY_AGC_D};
		/* Read the AGC registers for all channels */
		for (i = 0; i < IGP02E1000_PHY_CHANNEL_NUM; i++) {
			ret_val = em_read_phy_reg(hw, agc_reg_array[i],
			    &phy_data);
			if (ret_val)
				return ret_val;
			/*
			 * Getting bits 15:9, which represent the combination
			 * of course and fine gain values.  The result is a
			 * number that can be put into the lookup table to
			 * obtain the approximate cable length.
			 */
			cur_agc_index = (phy_data >>
			    IGP02E1000_AGC_LENGTH_SHIFT) &
			    IGP02E1000_AGC_LENGTH_MASK;

			/* Array index bound check. */
			if ((cur_agc_index >= IGP02E1000_AGC_LENGTH_TABLE_SIZE)
			    || (cur_agc_index == 0))
				return -E1000_ERR_PHY;

			/* Remove min & max AGC values from calculation. */
			if (em_igp_2_cable_length_table[min_agc_index] >
			    em_igp_2_cable_length_table[cur_agc_index])
				min_agc_index = cur_agc_index;
			if (em_igp_2_cable_length_table[max_agc_index] <
			    em_igp_2_cable_length_table[cur_agc_index])
				max_agc_index = cur_agc_index;

			agc_value += em_igp_2_cable_length_table
			    [cur_agc_index];
		}

		agc_value -= (em_igp_2_cable_length_table[min_agc_index] +
		    em_igp_2_cable_length_table[max_agc_index]);
		agc_value /= (IGP02E1000_PHY_CHANNEL_NUM - 2);
		/*
		 * Calculate cable length with the error range of +/- 10
		 * meters.
		 */
		*min_length = ((agc_value - IGP02E1000_AGC_RANGE) > 0) ?
		    (agc_value - IGP02E1000_AGC_RANGE) : 0;
		*max_length = agc_value + IGP02E1000_AGC_RANGE;
	}
	return E1000_SUCCESS;
}

static int32_t
em_check_downshift(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_check_downshift");

	if (hw->phy_type == em_phy_igp ||
	    hw->phy_type == em_phy_igp_3 ||
	    hw->phy_type == em_phy_igp_2) {
		ret_val = em_read_phy_reg(hw, IGP01E1000_PHY_LINK_HEALTH,
		    &phy_data);
		if (ret_val)
			return ret_val;

		hw->speed_downgraded = (phy_data &
		    IGP01E1000_PLHR_SS_DOWNGRADE) ? 1 : 0;
	} else if ((hw->phy_type == em_phy_m88) ||
	    (hw->phy_type == em_phy_gg82563) ||
	    (hw->phy_type == em_phy_oem) ||
	    (hw->phy_type == em_phy_82578)) {
		ret_val = em_read_phy_reg(hw, M88E1000_PHY_SPEC_STATUS,
		    &phy_data);
		if (ret_val)
			return ret_val;

		hw->speed_downgraded = (phy_data & M88E1000_PSSR_DOWNSHIFT) >>
		    M88E1000_PSSR_DOWNSHIFT_SHIFT;
	} else if (hw->phy_type == em_phy_ife) {
		/* em_phy_ife supports 10/100 speed only */
		hw->speed_downgraded = FALSE;
	}
	return E1000_SUCCESS;
}

static int32_t
em_config_dsp_after_link_change(struct em_hw *hw, boolean_t link_up)
{
	int32_t  ret_val;
	uint16_t phy_data, phy_saved_data, speed, duplex, i;
	uint16_t dsp_reg_array[IGP01E1000_PHY_CHANNEL_NUM] =
	    {IGP01E1000_PHY_AGC_PARAM_A, IGP01E1000_PHY_AGC_PARAM_B,
	    IGP01E1000_PHY_AGC_PARAM_C, IGP01E1000_PHY_AGC_PARAM_D};
	uint16_t min_length, max_length;
	DEBUGFUNC("em_config_dsp_after_link_change");

	if (hw->phy_type != em_phy_igp)
		return E1000_SUCCESS;

	if (link_up) {
		ret_val = em_get_speed_and_duplex(hw, &speed, &duplex);
		if (ret_val) {
			DEBUGOUT("Error getting link speed and duplex\n");
			return ret_val;
		}
		if (speed == SPEED_1000) {

			ret_val = em_get_cable_length(hw, &min_length, &max_length);
			if (ret_val)
				return ret_val;

			if ((hw->dsp_config_state == em_dsp_config_enabled) &&
			    min_length >= em_igp_cable_length_50) {

				for (i = 0; i < IGP01E1000_PHY_CHANNEL_NUM;
				    i++) {
					ret_val = em_read_phy_reg(hw,
					    dsp_reg_array[i], &phy_data);
					if (ret_val)
						return ret_val;

					phy_data &=
					    ~IGP01E1000_PHY_EDAC_MU_INDEX;

					ret_val = em_write_phy_reg(hw,
					    dsp_reg_array[i], phy_data);
					if (ret_val)
						return ret_val;
				}
				hw->dsp_config_state = em_dsp_config_activated;
			}
			if ((hw->ffe_config_state == em_ffe_config_enabled) &&
			    (min_length < em_igp_cable_length_50)) {

				uint16_t ffe_idle_err_timeout =
				    FFE_IDLE_ERR_COUNT_TIMEOUT_20;
				uint32_t idle_errs = 0;
				/* clear previous idle error counts */
				ret_val = em_read_phy_reg(hw, PHY_1000T_STATUS,
				    &phy_data);
				if (ret_val)
					return ret_val;

				for (i = 0; i < ffe_idle_err_timeout; i++) {
					usec_delay(1000);
					ret_val = em_read_phy_reg(hw,
					    PHY_1000T_STATUS, &phy_data);
					if (ret_val)
						return ret_val;

					idle_errs += (phy_data &
					    SR_1000T_IDLE_ERROR_CNT);
					if (idle_errs >
					    SR_1000T_PHY_EXCESSIVE_IDLE_ERR_COUNT) {
						hw->ffe_config_state =
						    em_ffe_config_active;

						ret_val = em_write_phy_reg(hw,
						    IGP01E1000_PHY_DSP_FFE,
						    IGP01E1000_PHY_DSP_FFE_CM_CP);
						if (ret_val)
							return ret_val;
						break;
					}
					if (idle_errs)
						ffe_idle_err_timeout =
						    FFE_IDLE_ERR_COUNT_TIMEOUT_100;
				}
			}
		}
	} else {
		if (hw->dsp_config_state == em_dsp_config_activated) {
			/*
			 * Save off the current value of register 0x2F5B to
			 * be restored at the end of the routines.
			 */
			ret_val = em_read_phy_reg(hw, 0x2F5B, &phy_saved_data);

			if (ret_val)
				return ret_val;

			/* Disable the PHY transmitter */
			ret_val = em_write_phy_reg(hw, 0x2F5B, 0x0003);

			if (ret_val)
				return ret_val;

			msec_delay_irq(20);

			ret_val = em_write_phy_reg(hw, 0x0000,
			    IGP01E1000_IEEE_FORCE_GIGA);
			if (ret_val)
				return ret_val;
			for (i = 0; i < IGP01E1000_PHY_CHANNEL_NUM; i++) {
				ret_val = em_read_phy_reg(hw, dsp_reg_array[i],
				    &phy_data);
				if (ret_val)
					return ret_val;

				phy_data &= ~IGP01E1000_PHY_EDAC_MU_INDEX;
				phy_data |=
				    IGP01E1000_PHY_EDAC_SIGN_EXT_9_BITS;

				ret_val = em_write_phy_reg(hw,
				    dsp_reg_array[i], phy_data);
				if (ret_val)
					return ret_val;
			}

			ret_val = em_write_phy_reg(hw, 0x0000,
			    IGP01E1000_IEEE_RESTART_AUTONEG);
			if (ret_val)
				return ret_val;

			msec_delay_irq(20);

			/* Now enable the transmitter */
			ret_val = em_write_phy_reg(hw, 0x2F5B, phy_saved_data);

			if (ret_val)
				return ret_val;

			hw->dsp_config_state = em_dsp_config_enabled;
		}
		if (hw->ffe_config_state == em_ffe_config_active) {
			/*
			 * Save off the current value of register 0x2F5B to
			 * be restored at the end of the routines.
			 */
			ret_val = em_read_phy_reg(hw, 0x2F5B, &phy_saved_data);

			if (ret_val)
				return ret_val;

			/* Disable the PHY transmitter */
			ret_val = em_write_phy_reg(hw, 0x2F5B, 0x0003);

			if (ret_val)
				return ret_val;

			msec_delay_irq(20);

			ret_val = em_write_phy_reg(hw, 0x0000,
			    IGP01E1000_IEEE_FORCE_GIGA);
			if (ret_val)
				return ret_val;
			ret_val = em_write_phy_reg(hw, IGP01E1000_PHY_DSP_FFE,
			    IGP01E1000_PHY_DSP_FFE_DEFAULT);
			if (ret_val)
				return ret_val;

			ret_val = em_write_phy_reg(hw, 0x0000,
			    IGP01E1000_IEEE_RESTART_AUTONEG);
			if (ret_val)
				return ret_val;

			msec_delay_irq(20);

			/* Now enable the transmitter */
			ret_val = em_write_phy_reg(hw, 0x2F5B, phy_saved_data);

			if (ret_val)
				return ret_val;

			hw->ffe_config_state = em_ffe_config_enabled;
		}
	}
	return E1000_SUCCESS;
}

static int32_t
em_set_phy_mode(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t eeprom_data;
	DEBUGFUNC("em_set_phy_mode");

	if ((hw->mac_type == em_82545_rev_3) &&
	    (hw->media_type == em_media_type_copper)) {
		ret_val = em_read_eeprom(hw, EEPROM_PHY_CLASS_WORD, 1,
		    &eeprom_data);
		if (ret_val) {
			return ret_val;
		}
		if ((eeprom_data != EEPROM_RESERVED_WORD) &&
		    (eeprom_data & EEPROM_PHY_CLASS_A)) {
			ret_val = em_write_phy_reg(hw,
			    M88E1000_PHY_PAGE_SELECT, 0x000B);
			if (ret_val)
				return ret_val;
			ret_val = em_write_phy_reg(hw,
			    M88E1000_PHY_GEN_CONTROL, 0x8104);
			if (ret_val)
				return ret_val;

			hw->phy_reset_disable = FALSE;
		}
	}
	return E1000_SUCCESS;
}

static int32_t
em_set_d3_lplu_state(struct em_hw *hw, boolean_t active)
{
	uint32_t phy_ctrl = 0;
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_set_d3_lplu_state");

	if (hw->phy_type != em_phy_igp && hw->phy_type != em_phy_igp_2
	    && hw->phy_type != em_phy_igp_3)
		return E1000_SUCCESS;
	/*
	 * During driver activity LPLU should not be used or it will attain
	 * link from the lowest speeds starting from 10Mbps. The capability
	 * is used for Dx transitions and states
	 */
	if (hw->mac_type == em_82541_rev_2 || hw->mac_type == em_82547_rev_2) {
		ret_val = em_read_phy_reg(hw, IGP01E1000_GMII_FIFO, &phy_data);
		if (ret_val)
			return ret_val;
	} else if (IS_ICH8(hw->mac_type)) {
		/*
		 * MAC writes into PHY register based on the state transition
		 * and start auto-negotiation. SW driver can overwrite the
		 * settings in CSR PHY power control E1000_PHY_CTRL register.
		 */
		phy_ctrl = E1000_READ_REG(hw, PHY_CTRL);
	} else {
		ret_val = em_read_phy_reg(hw, IGP02E1000_PHY_POWER_MGMT,
		    &phy_data);
		if (ret_val)
			return ret_val;
	}

	if (!active) {
		if (hw->mac_type == em_82541_rev_2 ||
		    hw->mac_type == em_82547_rev_2) {
			phy_data &= ~IGP01E1000_GMII_FLEX_SPD;
			ret_val = em_write_phy_reg(hw, IGP01E1000_GMII_FIFO,
			    phy_data);
			if (ret_val)
				return ret_val;
		} else {
			if (IS_ICH8(hw->mac_type)) {
				phy_ctrl &= ~E1000_PHY_CTRL_NOND0A_LPLU;
				E1000_WRITE_REG(hw, PHY_CTRL, phy_ctrl);
			} else {
				phy_data &= ~IGP02E1000_PM_D3_LPLU;
				ret_val = em_write_phy_reg(hw,
				    IGP02E1000_PHY_POWER_MGMT, phy_data);
				if (ret_val)
					return ret_val;
			}
		}
		/*
		 * LPLU and SmartSpeed are mutually exclusive.  LPLU is used
		 * during Dx states where the power conservation is most
		 * important.  During driver activity we should enable
		 * SmartSpeed, so performance is maintained.
		 */
		if (hw->smart_speed == em_smart_speed_on) {
			ret_val = em_read_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, &phy_data);
			if (ret_val)
				return ret_val;

			phy_data |= IGP01E1000_PSCFR_SMART_SPEED;
			ret_val = em_write_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, phy_data);
			if (ret_val)
				return ret_val;
		} else if (hw->smart_speed == em_smart_speed_off) {
			ret_val = em_read_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, &phy_data);
			if (ret_val)
				return ret_val;

			phy_data &= ~IGP01E1000_PSCFR_SMART_SPEED;
			ret_val = em_write_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, phy_data);
			if (ret_val)
				return ret_val;
		}
	} else if ((hw->autoneg_advertised == AUTONEG_ADVERTISE_SPEED_DEFAULT)
	    || (hw->autoneg_advertised == AUTONEG_ADVERTISE_10_ALL) ||
	    (hw->autoneg_advertised == AUTONEG_ADVERTISE_10_100_ALL)) {

		if (hw->mac_type == em_82541_rev_2 ||
		    hw->mac_type == em_82547_rev_2) {
			phy_data |= IGP01E1000_GMII_FLEX_SPD;
			ret_val = em_write_phy_reg(hw, IGP01E1000_GMII_FIFO,
			    phy_data);
			if (ret_val)
				return ret_val;
		} else {
			if (IS_ICH8(hw->mac_type)) {
				phy_ctrl |= E1000_PHY_CTRL_NOND0A_LPLU;
				E1000_WRITE_REG(hw, PHY_CTRL, phy_ctrl);
			} else {
				phy_data |= IGP02E1000_PM_D3_LPLU;
				ret_val = em_write_phy_reg(hw,
				    IGP02E1000_PHY_POWER_MGMT, phy_data);
				if (ret_val)
					return ret_val;
			}
		}

		/* When LPLU is enabled we should disable SmartSpeed */
		ret_val = em_read_phy_reg(hw, IGP01E1000_PHY_PORT_CONFIG,
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data &= ~IGP01E1000_PSCFR_SMART_SPEED;
		ret_val = em_write_phy_reg(hw, IGP01E1000_PHY_PORT_CONFIG,
		    phy_data);
		if (ret_val)
			return ret_val;

	}
	return E1000_SUCCESS;
}

static int32_t
em_set_d0_lplu_state(struct em_hw *hw, boolean_t active)
{
	uint32_t phy_ctrl = 0;
	int32_t  ret_val;
	uint16_t phy_data;
	DEBUGFUNC("em_set_d0_lplu_state");

	if (hw->mac_type <= em_82547_rev_2)
		return E1000_SUCCESS;

	if (IS_ICH8(hw->mac_type)) {
		phy_ctrl = E1000_READ_REG(hw, PHY_CTRL);
	} else {
		ret_val = em_read_phy_reg(hw, IGP02E1000_PHY_POWER_MGMT,
		    &phy_data);
		if (ret_val)
			return ret_val;
	}

	if (!active) {
		if (IS_ICH8(hw->mac_type)) {
			phy_ctrl &= ~E1000_PHY_CTRL_D0A_LPLU;
			E1000_WRITE_REG(hw, PHY_CTRL, phy_ctrl);
		} else {
			phy_data &= ~IGP02E1000_PM_D0_LPLU;
			ret_val = em_write_phy_reg(hw,
			    IGP02E1000_PHY_POWER_MGMT, phy_data);
			if (ret_val)
				return ret_val;
		}
		/*
		 * LPLU and SmartSpeed are mutually exclusive.  LPLU is used
		 * during Dx states where the power conservation is most
		 * important.  During driver activity we should enable
		 * SmartSpeed, so performance is maintained.
		 */
		if (hw->smart_speed == em_smart_speed_on) {
			ret_val = em_read_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, &phy_data);
			if (ret_val)
				return ret_val;

			phy_data |= IGP01E1000_PSCFR_SMART_SPEED;
			ret_val = em_write_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, phy_data);
			if (ret_val)
				return ret_val;
		} else if (hw->smart_speed == em_smart_speed_off) {
			ret_val = em_read_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, &phy_data);
			if (ret_val)
				return ret_val;

			phy_data &= ~IGP01E1000_PSCFR_SMART_SPEED;
			ret_val = em_write_phy_reg(hw,
			    IGP01E1000_PHY_PORT_CONFIG, phy_data);
			if (ret_val)
				return ret_val;
		}
	} else {
		if (IS_ICH8(hw->mac_type)) {
			phy_ctrl |= E1000_PHY_CTRL_D0A_LPLU;
			E1000_WRITE_REG(hw, PHY_CTRL, phy_ctrl);
		} else {
			phy_data |= IGP02E1000_PM_D0_LPLU;
			ret_val = em_write_phy_reg(hw,
			    IGP02E1000_PHY_POWER_MGMT, phy_data);
			if (ret_val)
				return ret_val;
		}

		/* When LPLU is enabled we should disable SmartSpeed */
		ret_val = em_read_phy_reg(hw, IGP01E1000_PHY_PORT_CONFIG,
		    &phy_data);
		if (ret_val)
			return ret_val;

		phy_data &= ~IGP01E1000_PSCFR_SMART_SPEED;
		ret_val = em_write_phy_reg(hw, IGP01E1000_PHY_PORT_CONFIG,
		    phy_data);
		if (ret_val)
			return ret_val;

	}
	return E1000_SUCCESS;
}

static int32_t
em_set_lplu_state_pchlan(struct em_hw *hw, boolean_t active)
{
	int32_t ret_val = E1000_SUCCESS;
	uint16_t oem_reg;

	DEBUGFUNC("e1000_set_lplu_state_pchlan");

	ret_val = em_read_phy_reg(hw, HV_OEM_BITS, &oem_reg);
	if (ret_val)
		goto out;

	if (active)
		oem_reg |= HV_OEM_BITS_LPLU;
	else
		oem_reg &= ~HV_OEM_BITS_LPLU;

	oem_reg |= HV_OEM_BITS_RESTART_AN;
	ret_val = em_write_phy_reg(hw, HV_OEM_BITS, oem_reg);

out:
	return ret_val;
}

static int32_t
em_set_vco_speed(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t default_page = 0;
	uint16_t phy_data;
	DEBUGFUNC("em_set_vco_speed");

	switch (hw->mac_type) {
	case em_82545_rev_3:
	case em_82546_rev_3:
		break;
	default:
		return E1000_SUCCESS;
	}

	/* Set PHY register 30, page 5, bit 8 to 0 */

	ret_val = em_read_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, &default_page);
	if (ret_val)
		return ret_val;

	ret_val = em_write_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, 0x0005);
	if (ret_val)
		return ret_val;

	ret_val = em_read_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, &phy_data);
	if (ret_val)
		return ret_val;

	phy_data &= ~M88E1000_PHY_VCO_REG_BIT8;
	ret_val = em_write_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, phy_data);
	if (ret_val)
		return ret_val;

	/* Set PHY register 30, page 4, bit 11 to 1 */

	ret_val = em_write_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, 0x0004);
	if (ret_val)
		return ret_val;

	ret_val = em_read_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, &phy_data);
	if (ret_val)
		return ret_val;

	phy_data |= M88E1000_PHY_VCO_REG_BIT11;
	ret_val = em_write_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, phy_data);
	if (ret_val)
		return ret_val;

	ret_val = em_write_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, default_page);
	if (ret_val)
		return ret_val;

	return E1000_SUCCESS;
}

static int32_t
em_host_if_read_cookie(struct em_hw *hw, uint8_t *buffer)
{
	uint8_t  i;
	uint32_t offset = E1000_MNG_DHCP_COOKIE_OFFSET;
	uint8_t  length = E1000_MNG_DHCP_COOKIE_LENGTH;
	length = (length >> 2);
	offset = (offset >> 2);

	for (i = 0; i < length; i++) {
		*((uint32_t *) buffer + i) =
		    E1000_READ_REG_ARRAY_DWORD(hw, HOST_IF, offset + i);
	}
	return E1000_SUCCESS;
}

static int32_t
em_mng_enable_host_if(struct em_hw *hw)
{
	uint32_t hicr;
	uint8_t  i;
	/* Check that the host interface is enabled. */
	hicr = E1000_READ_REG(hw, HICR);
	if ((hicr & E1000_HICR_EN) == 0) {
		DEBUGOUT("E1000_HOST_EN bit disabled.\n");
		return -E1000_ERR_HOST_INTERFACE_COMMAND;
	}
	/* check the previous command is completed */
	for (i = 0; i < E1000_MNG_DHCP_COMMAND_TIMEOUT; i++) {
		hicr = E1000_READ_REG(hw, HICR);
		if (!(hicr & E1000_HICR_C))
			break;
		msec_delay_irq(1);
	}

	if (i == E1000_MNG_DHCP_COMMAND_TIMEOUT) {
		DEBUGOUT("Previous command timeout failed .\n");
		return -E1000_ERR_HOST_INTERFACE_COMMAND;
	}
	return E1000_SUCCESS;
}

static boolean_t
em_check_mng_mode(struct em_hw *hw)
{
	uint32_t fwsm;
	fwsm = E1000_READ_REG(hw, FWSM);

	if (IS_ICH8(hw->mac_type)) {
		if ((fwsm & E1000_FWSM_MODE_MASK) ==
		    (E1000_MNG_ICH_IAMT_MODE << E1000_FWSM_MODE_SHIFT))
			return TRUE;
	} else if ((fwsm & E1000_FWSM_MODE_MASK) ==
	    (E1000_MNG_IAMT_MODE << E1000_FWSM_MODE_SHIFT))
		return TRUE;

	return FALSE;
}

static uint8_t
em_calculate_mng_checksum(char *buffer, uint32_t length)
{
	uint8_t  sum = 0;
	uint32_t i;
	if (!buffer)
		return 0;

	for (i = 0; i < length; i++)
		sum += buffer[i];

	return (uint8_t) (0 - sum);
}

static boolean_t
em_enable_tx_pkt_filtering(struct em_hw *hw)
{
	/* called in init as well as watchdog timer functions */
	int32_t   ret_val, checksum;
	boolean_t tx_filter = FALSE;
	struct em_host_mng_dhcp_cookie *hdr = &(hw->mng_cookie);
	uint8_t   *buffer = (uint8_t *) & (hw->mng_cookie);
	if (em_check_mng_mode(hw)) {
		ret_val = em_mng_enable_host_if(hw);
		if (ret_val == E1000_SUCCESS) {
			ret_val = em_host_if_read_cookie(hw, buffer);
			if (ret_val == E1000_SUCCESS) {
				checksum = hdr->checksum;
				hdr->checksum = 0;
				if ((hdr->signature == E1000_IAMT_SIGNATURE) &&
				    checksum == em_calculate_mng_checksum(
				    (char *) buffer, 
				    E1000_MNG_DHCP_COOKIE_LENGTH)) {
					if (hdr->status &
					    E1000_MNG_DHCP_COOKIE_STATUS_PARSING_SUPPORT)
						tx_filter = TRUE;
				} else
					tx_filter = TRUE;
			} else
				tx_filter = TRUE;
		}
	}
	hw->tx_pkt_filtering = tx_filter;
	return tx_filter;
}

static int32_t
em_polarity_reversal_workaround(struct em_hw *hw)
{
	int32_t  ret_val;
	uint16_t mii_status_reg;
	uint16_t i;
	/* Polarity reversal workaround for forced 10F/10H links. */

	/* Disable the transmitter on the PHY */
	ret_val = em_write_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, 0x0019);
	if (ret_val)
		return ret_val;
	ret_val = em_write_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, 0xFFFF);
	if (ret_val)
		return ret_val;

	ret_val = em_write_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, 0x0000);
	if (ret_val)
		return ret_val;

	/* This loop will early-out if the NO link condition has been met. */
	for (i = PHY_FORCE_TIME; i > 0; i--) {
		/*
		 * Read the MII Status Register and wait for Link Status bit
		 * to be clear.
		 */

		ret_val = em_read_phy_reg(hw, PHY_STATUS, &mii_status_reg);
		if (ret_val)
			return ret_val;

		ret_val = em_read_phy_reg(hw, PHY_STATUS, &mii_status_reg);
		if (ret_val)
			return ret_val;

		if ((mii_status_reg & ~MII_SR_LINK_STATUS) == 0)
			break;
		msec_delay_irq(100);
	}

	/* Recommended delay time after link has been lost */
	msec_delay_irq(1000);

	/* Now we will re-enable the transmitter on the PHY */

	ret_val = em_write_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, 0x0019);
	if (ret_val)
		return ret_val;
	msec_delay_irq(50);
	ret_val = em_write_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, 0xFFF0);
	if (ret_val)
		return ret_val;
	msec_delay_irq(50);
	ret_val = em_write_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, 0xFF00);
	if (ret_val)
		return ret_val;
	msec_delay_irq(50);
	ret_val = em_write_phy_reg(hw, M88E1000_PHY_GEN_CONTROL, 0x0000);
	if (ret_val)
		return ret_val;

	ret_val = em_write_phy_reg(hw, M88E1000_PHY_PAGE_SELECT, 0x0000);
	if (ret_val)
		return ret_val;

	/* This loop will early-out if the link condition has been met. */
	for (i = PHY_FORCE_TIME; i > 0; i--) {
		/*
		 * Read the MII Status Register and wait for Link Status bit
		 * to be set.
		 */

		ret_val = em_read_phy_reg(hw, PHY_STATUS, &mii_status_reg);
		if (ret_val)
			return ret_val;

		ret_val = em_read_phy_reg(hw, PHY_STATUS, &mii_status_reg);
		if (ret_val)
			return ret_val;

		if (mii_status_reg & MII_SR_LINK_STATUS)
			break;
		msec_delay_irq(100);
	}
	return E1000_SUCCESS;
}

static void
em_set_pci_express_master_disable(struct em_hw *hw)
{
	uint32_t ctrl;
	DEBUGFUNC("em_set_pci_express_master_disable");

	if (hw->bus_type != em_bus_type_pci_express)
		return;

	ctrl = E1000_READ_REG(hw, CTRL);
	ctrl |= E1000_CTRL_GIO_MASTER_DISABLE;
	E1000_WRITE_REG(hw, CTRL, ctrl);
}

static int32_t
em_disable_pciex_master(struct em_hw *hw)
{
	int32_t timeout = MASTER_DISABLE_TIMEOUT;	/* 80ms */
	DEBUGFUNC("em_disable_pciex_master");

	if (hw->bus_type != em_bus_type_pci_express)
		return E1000_SUCCESS;

	em_set_pci_express_master_disable(hw);

	while (timeout) {
		if (!(E1000_READ_REG(hw, STATUS) & 
		    E1000_STATUS_GIO_MASTER_ENABLE))
			break;
		else
			usec_delay(100);
		timeout--;
	}

	if (!timeout) {
		DEBUGOUT("Master requests are pending.\n");
		return -E1000_ERR_MASTER_REQUESTS_PENDING;
	}
	return E1000_SUCCESS;
}

static int32_t
em_get_auto_rd_done(struct em_hw *hw)
{
	int32_t timeout = AUTO_READ_DONE_TIMEOUT;
	DEBUGFUNC("em_get_auto_rd_done");

	switch (hw->mac_type) {
	default:
		msec_delay(5);
		break;
	case em_82571:
	case em_82572:
	case em_82573:
	case em_82574:
	case em_82575:
	case em_82576:
	case em_82580:
	case em_80003es2lan:
	case em_i210:
	case em_i350:
	case em_ich8lan:
	case em_ich9lan:
	case em_ich10lan:
	case em_pchlan:
	case em_pch2lan:
	case em_pch_lpt:
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		while (timeout) {
			if (E1000_READ_REG(hw, EECD) & E1000_EECD_AUTO_RD)
				break;
			else
				msec_delay(1);
			timeout--;
		}

		if (!timeout) {
			DEBUGOUT("Auto read by HW from EEPROM has not"
			    " completed.\n");
			return -E1000_ERR_RESET;
		}
		break;
	}
	/*
	 * PHY configuration from NVM just starts after EECD_AUTO_RD sets to
	 * high. Need to wait for PHY configuration completion before
	 * accessing NVM and PHY.
	 */
	if ((hw->mac_type == em_82573) || (hw->mac_type == em_82574))
		msec_delay(25);

	return E1000_SUCCESS;
}

static int32_t
em_get_phy_cfg_done(struct em_hw *hw)
{
	int32_t  timeout = PHY_CFG_TIMEOUT;
	uint32_t cfg_mask = E1000_NVM_CFG_DONE_PORT_0;
	DEBUGFUNC("em_get_phy_cfg_done");

	switch (hw->mac_type) {
	default:
		msec_delay_irq(10);
		break;
	case em_80003es2lan:
	case em_82575:
	case em_82576:
	case em_82580:
	case em_i350:
		switch (hw->bus_func) {
		case 1:
			cfg_mask = E1000_NVM_CFG_DONE_PORT_1;
			break;
		case 2:
			cfg_mask = E1000_NVM_CFG_DONE_PORT_2;
			break;
		case 3:
			cfg_mask = E1000_NVM_CFG_DONE_PORT_3;
			break;
		}
		/* FALLTHROUGH */
	case em_82571:
	case em_82572:
		while (timeout) {
			if (E1000_READ_REG(hw, EEMNGCTL) & cfg_mask)
				break;
			else
				msec_delay(1);
			timeout--;
		}
		if (!timeout) {
			DEBUGOUT("MNG configuration cycle has not completed."
			    "\n");
		}
		break;
	}

	return E1000_SUCCESS;
}

static int32_t
em_get_hw_eeprom_semaphore(struct em_hw *hw)
{
	int32_t  timeout;
	uint32_t swsm;
	DEBUGFUNC("em_get_hw_eeprom_semaphore");

	if (!hw->eeprom_semaphore_present)
		return E1000_SUCCESS;

	if (hw->mac_type == em_80003es2lan) {
		/* Get the SW semaphore. */
		if (em_get_software_semaphore(hw) != E1000_SUCCESS)
			return -E1000_ERR_EEPROM;
	}
	/* Get the FW semaphore. */
	timeout = hw->eeprom.word_size + 1;
	while (timeout) {
		swsm = E1000_READ_REG(hw, SWSM);
		swsm |= E1000_SWSM_SWESMBI;
		E1000_WRITE_REG(hw, SWSM, swsm);
		/* if we managed to set the bit we got the semaphore. */
		swsm = E1000_READ_REG(hw, SWSM);
		if (swsm & E1000_SWSM_SWESMBI)
			break;

		usec_delay(50);
		timeout--;
	}

	if (!timeout) {
		/* Release semaphores */
		em_put_hw_eeprom_semaphore(hw);
		DEBUGOUT("Driver can't access the Eeprom - SWESMBI bit is set."
		    "\n");
		return -E1000_ERR_EEPROM;
	}
	return E1000_SUCCESS;
}

static void
em_put_hw_eeprom_semaphore(struct em_hw *hw)
{
	uint32_t swsm;
	DEBUGFUNC("em_put_hw_eeprom_semaphore");

	if (!hw->eeprom_semaphore_present)
		return;

	swsm = E1000_READ_REG(hw, SWSM);
	if (hw->mac_type == em_80003es2lan) {
		/* Release both semaphores. */
		swsm &= ~(E1000_SWSM_SMBI | E1000_SWSM_SWESMBI);
	} else
		swsm &= ~(E1000_SWSM_SWESMBI);
	E1000_WRITE_REG(hw, SWSM, swsm);
}

static int32_t
em_get_software_semaphore(struct em_hw *hw)
{
	int32_t  timeout = hw->eeprom.word_size + 1;
	uint32_t swsm;
	DEBUGFUNC("em_get_software_semaphore");

	if (hw->mac_type != em_80003es2lan)
		return E1000_SUCCESS;

	while (timeout) {
		swsm = E1000_READ_REG(hw, SWSM);
		/*
		 * If SMBI bit cleared, it is now set and we hold the
		 * semaphore
		 */
		if (!(swsm & E1000_SWSM_SMBI))
			break;
		msec_delay_irq(1);
		timeout--;
	}

	if (!timeout) {
		DEBUGOUT("Driver can't access device - SMBI bit is set.\n");
		return -E1000_ERR_RESET;
	}
	return E1000_SUCCESS;
}

static void
em_release_software_semaphore(struct em_hw *hw)
{
	uint32_t swsm;
	DEBUGFUNC("em_release_software_semaphore");

	if (hw->mac_type != em_80003es2lan)
		return;

	swsm = E1000_READ_REG(hw, SWSM);
	/* Release the SW semaphores. */
	swsm &= ~E1000_SWSM_SMBI;
	E1000_WRITE_REG(hw, SWSM, swsm);
}

static int32_t
em_check_phy_reset_block(struct em_hw *hw)
{
	uint32_t manc = 0;
	uint32_t fwsm = 0;
	DEBUGFUNC("em_check_phy_reset_block\n");

	if (IS_ICH8(hw->mac_type)) {
		int i = 0;
		int blocked = 0;
		do {
			fwsm = E1000_READ_REG(hw, FWSM);
			if (!(fwsm & E1000_FWSM_RSPCIPHY)) {
				blocked = 1;
				msec_delay(10);
				continue;
			}
			blocked = 0;
		} while (blocked && (i++ < 30));
		return blocked ? E1000_BLK_PHY_RESET : E1000_SUCCESS;
	}
	if (hw->mac_type > em_82547_rev_2)
		manc = E1000_READ_REG(hw, MANC);
	return (manc & E1000_MANC_BLK_PHY_RST_ON_IDE) ?
	    E1000_BLK_PHY_RESET : E1000_SUCCESS;
}

static int32_t
em_set_pci_ex_no_snoop(struct em_hw *hw, uint32_t no_snoop)
{
	uint32_t gcr_reg = 0;
	DEBUGFUNC("em_set_pci_ex_no_snoop");

	if (hw->bus_type == em_bus_type_unknown)
		em_get_bus_info(hw);

	if (hw->bus_type != em_bus_type_pci_express)
		return E1000_SUCCESS;

	if (no_snoop) {
		gcr_reg = E1000_READ_REG(hw, GCR);
		gcr_reg &= ~(PCI_EX_NO_SNOOP_ALL);
		gcr_reg |= no_snoop;
		E1000_WRITE_REG(hw, GCR, gcr_reg);
	}
	if (IS_ICH8(hw->mac_type)) {
		uint32_t ctrl_ext;
		ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
		ctrl_ext |= E1000_CTRL_EXT_RO_DIS;
		E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
	}
	return E1000_SUCCESS;
}

static int32_t
em_get_software_flag(struct em_hw *hw)
{
	int32_t  timeout = PHY_CFG_TIMEOUT;
	uint32_t extcnf_ctrl;
	DEBUGFUNC("em_get_software_flag");

	if (IS_ICH8(hw->mac_type)) {
		if (hw->sw_flag) {
			hw->sw_flag++;
			return E1000_SUCCESS;
		}
		while (timeout) {
			extcnf_ctrl = E1000_READ_REG(hw, EXTCNF_CTRL);
			if (!(extcnf_ctrl & E1000_EXTCNF_CTRL_SWFLAG))
				break;
			msec_delay_irq(1);
			timeout--;
		}
		if (!timeout) {
			printf("%s: SW has already locked the resource?\n",
			    __func__);
			return -E1000_ERR_CONFIG;
		}
		timeout = SW_FLAG_TIMEOUT;
		extcnf_ctrl |= E1000_EXTCNF_CTRL_SWFLAG;
		E1000_WRITE_REG(hw, EXTCNF_CTRL, extcnf_ctrl);

		while (timeout) {
			extcnf_ctrl = E1000_READ_REG(hw, EXTCNF_CTRL);
			if (extcnf_ctrl & E1000_EXTCNF_CTRL_SWFLAG)
				break;
			msec_delay_irq(1);
			timeout--;
		}

		if (!timeout) {
			printf("Failed to acquire the semaphore, FW or HW "
			    "has it: FWSM=0x%8.8x EXTCNF_CTRL=0x%8.8x)\n",
			    E1000_READ_REG(hw, FWSM), extcnf_ctrl);
			extcnf_ctrl &= ~E1000_EXTCNF_CTRL_SWFLAG;
			E1000_WRITE_REG(hw, EXTCNF_CTRL, extcnf_ctrl);
			return -E1000_ERR_CONFIG;
		}
	}
	hw->sw_flag++;
	return E1000_SUCCESS;
}

static void
em_release_software_flag(struct em_hw *hw)
{
	uint32_t extcnf_ctrl;
	DEBUGFUNC("em_release_software_flag");

	if (IS_ICH8(hw->mac_type)) {
		KASSERT(hw->sw_flag > 0);
		if (--hw->sw_flag > 0)
			return;
		extcnf_ctrl = E1000_READ_REG(hw, EXTCNF_CTRL);
		extcnf_ctrl &= ~E1000_EXTCNF_CTRL_SWFLAG;
		E1000_WRITE_REG(hw, EXTCNF_CTRL, extcnf_ctrl);
	}
	return;
}

static int32_t
em_valid_nvm_bank_detect_ich8lan(struct em_hw *hw, uint32_t *bank)
{
	uint32_t eecd;
	uint32_t bank1_offset = hw->flash_bank_size * sizeof(uint16_t);
	uint32_t act_offset = E1000_ICH_NVM_SIG_WORD * 2 + 1;
	uint32_t nvm_dword = 0;
	uint8_t sig_byte = 0;
	int32_t ret_val;

	DEBUGFUNC("em_valid_nvm_bank_detect_ich8lan");

	switch (hw->mac_type) {
	case em_pch_spt:
	case em_pch_cnp:
	case em_pch_tgp:
	case em_pch_adp:
	case em_pch_mtp:
	case em_pch_ptp:
		bank1_offset = hw->flash_bank_size * 2;
		act_offset = E1000_ICH_NVM_SIG_WORD * 2;

		/* set bank to 0 in case flash read fails. */
		*bank = 0;

		/* Check bank 0 */
		ret_val = em_read_ich8_dword(hw, act_offset, &nvm_dword);
		if (ret_val)
			return ret_val;
		sig_byte = (uint8_t)((nvm_dword & 0xFF00) >> 8);
		if ((sig_byte & E1000_ICH_NVM_VALID_SIG_MASK) ==
		    E1000_ICH_NVM_SIG_VALUE) {
			*bank = 0;
			return 0;
		}

		/* Check bank 1 */
		ret_val = em_read_ich8_dword(hw, act_offset + bank1_offset,
		    &nvm_dword);
		if (ret_val)
			return ret_val;
		sig_byte = (uint8_t)((nvm_dword & 0xFF00) >> 8);
		if ((sig_byte & E1000_ICH_NVM_VALID_SIG_MASK) ==
		    E1000_ICH_NVM_SIG_VALUE) {
			*bank = 1;
			return 0;
		}

		DEBUGOUT("ERROR: No valid NVM bank present\n");
		return -1;
	case em_ich8lan:
	case em_ich9lan:
		eecd = E1000_READ_REG(hw, EECD);
		if ((eecd & E1000_EECD_SEC1VAL_VALID_MASK) ==
		    E1000_EECD_SEC1VAL_VALID_MASK) {
			if (eecd & E1000_EECD_SEC1VAL)
				*bank = 1;
			else
				*bank = 0;

			return E1000_SUCCESS;
		}
		DEBUGOUT("Unable to determine valid NVM bank via EEC - reading flash signature\n");
		/* fall-thru */
	default:
		/* set bank to 0 in case flash read fails */
		*bank = 0;

		/* Check bank 0 */
		ret_val = em_read_ich8_byte(hw, act_offset,
							&sig_byte);
		if (ret_val)
			return ret_val;
		if ((sig_byte & E1000_ICH_NVM_VALID_SIG_MASK) ==
		    E1000_ICH_NVM_SIG_VALUE) {
			*bank = 0;
			return E1000_SUCCESS;
		}

		/* Check bank 1 */
		ret_val = em_read_ich8_byte(hw, act_offset +
							bank1_offset,
							&sig_byte);
		if (ret_val)
			return ret_val;
		if ((sig_byte & E1000_ICH_NVM_VALID_SIG_MASK) ==
		    E1000_ICH_NVM_SIG_VALUE) {
			*bank = 1;
			return E1000_SUCCESS;
		}

		DEBUGOUT("ERROR: No valid NVM bank present\n");
		return -1;
	}
}

static int32_t
em_read_eeprom_spt(struct em_hw *hw, uint16_t offset, uint16_t words,
    uint16_t *data)
{
	int32_t  error = E1000_SUCCESS;
	uint32_t flash_bank = 0;
	uint32_t act_offset = 0;
	uint32_t bank_offset = 0;
	uint32_t dword = 0;
	uint16_t i = 0, add;

	/*
	 * We need to know which is the valid flash bank.  In the event that
	 * we didn't allocate eeprom_shadow_ram, we may not be managing
	 * flash_bank.  So it cannot be trusted and needs to be updated with
	 * each read.
	 */

	if (hw->mac_type < em_pch_spt)
		return -E1000_ERR_EEPROM;

	error = em_get_software_flag(hw);
	if (error != E1000_SUCCESS)
		return error;

	error = em_valid_nvm_bank_detect_ich8lan(hw, &flash_bank);
	if (error != E1000_SUCCESS) {
		DEBUGOUT("Could not detect valid bank, assuming bank 0\n");
		flash_bank = 0;
	}

	/*
	 * Adjust offset appropriately if we're on bank 1 - adjust for word
	 * size
	 */
	bank_offset = flash_bank * (hw->flash_bank_size * 2);

	for (i = add = 0; i < words; i += add) {
		if ((offset + i) % 2) {
			add = 1;
			if (hw->eeprom_shadow_ram != NULL
			    && hw->eeprom_shadow_ram[offset + i].modified) {
				data[i] =
				    hw->eeprom_shadow_ram[offset+i].eeprom_word;
				continue;
			}
			act_offset = bank_offset + (offset + i - 1) * 2;
		} else {
			add = 2;
			if (hw->eeprom_shadow_ram != NULL
			    && hw->eeprom_shadow_ram[offset+i].modified
			    && hw->eeprom_shadow_ram[offset+i+1].modified) {
				data[i] = hw->eeprom_shadow_ram[offset+i].eeprom_word;
				data[i+1] = hw->eeprom_shadow_ram[offset+i+1].eeprom_word;
				continue;
			}
			act_offset = bank_offset + (offset + i) * 2;
		}
		error = em_read_ich8_dword(hw, act_offset, &dword);
		if (error != E1000_SUCCESS)
			break;
		if (hw->eeprom_shadow_ram != NULL
		    && hw->eeprom_shadow_ram[offset+i].modified) {
			data[i] = hw->eeprom_shadow_ram[offset+i].eeprom_word;
		} else {
			if (add == 1)
				data[i] = dword >> 16;
			else
				data[i] = dword & 0xFFFFUL;
		}
		if (add == 1 || words-i == 1)
			continue;
		if (hw->eeprom_shadow_ram != NULL
		    && hw->eeprom_shadow_ram[offset+i+1].modified) {
			data[i+1] =
			    hw->eeprom_shadow_ram[offset+i+1].eeprom_word;
		} else {
			data[i+1] = dword >> 16;
		}
	}

	em_release_software_flag(hw);

	return error;
}

static int32_t
em_read_eeprom_ich8(struct em_hw *hw, uint16_t offset, uint16_t words,
    uint16_t *data)
{
	int32_t  error = E1000_SUCCESS;
	uint32_t flash_bank = 0;
	uint32_t act_offset = 0;
	uint32_t bank_offset = 0;
	uint16_t word = 0;
	uint16_t i = 0;
	/*
	 * We need to know which is the valid flash bank.  In the event that
	 * we didn't allocate eeprom_shadow_ram, we may not be managing
	 * flash_bank.  So it cannot be trusted and needs to be updated with
	 * each read.
	 */

	if (hw->mac_type >= em_pch_spt)
		return em_read_eeprom_spt(hw, offset, words, data);

	error = em_get_software_flag(hw);
	if (error != E1000_SUCCESS)
		return error;

	error = em_valid_nvm_bank_detect_ich8lan(hw, &flash_bank);
	if (error != E1000_SUCCESS) {
		DEBUGOUT("Could not detect valid bank, assuming bank 0\n");
		flash_bank = 0;
	}

	/*
	 * Adjust offset appropriately if we're on bank 1 - adjust for word
	 * size
	 */
	bank_offset = flash_bank * (hw->flash_bank_size * 2);

	for (i = 0; i < words; i++) {
		if (hw->eeprom_shadow_ram != NULL &&
		    hw->eeprom_shadow_ram[offset + i].modified == TRUE) {
			data[i] =
			    hw->eeprom_shadow_ram[offset + i].eeprom_word;
		} else {
			/* The NVM part needs a byte offset, hence * 2 */
			act_offset = bank_offset + ((offset + i) * 2);
			error = em_read_ich8_word(hw, act_offset, &word);
			if (error != E1000_SUCCESS)
				break;
			data[i] = word;
		}
	}

	em_release_software_flag(hw);

	return error;
}

static int32_t
em_ich8_cycle_init(struct em_hw *hw)
{
	union ich8_hws_flash_status hsfsts;
	int32_t error = E1000_ERR_EEPROM;
	int32_t i = 0;
	DEBUGFUNC("em_ich8_cycle_init");

	if (hw->mac_type >= em_pch_spt)
		hsfsts.regval = E1000_READ_ICH_FLASH_REG32(hw,
		    ICH_FLASH_HSFSTS) & 0xFFFFUL;
	else
		hsfsts.regval = E1000_READ_ICH_FLASH_REG16(hw,
		    ICH_FLASH_HSFSTS);

	/* May be check the Flash Des Valid bit in Hw status */
	if (hsfsts.hsf_status.fldesvalid == 0) {
		DEBUGOUT("Flash descriptor invalid.  SW Sequencing must be"
		    " used.");
		return error;
	}
	/* Clear FCERR in Hw status by writing 1 */
	/* Clear DAEL in Hw status by writing a 1 */
	hsfsts.hsf_status.flcerr = 1;
	hsfsts.hsf_status.dael = 1;
	if (hw->mac_type >= em_pch_spt)
		E1000_WRITE_ICH_FLASH_REG32(hw, ICH_FLASH_HSFSTS,
		    hsfsts.regval & 0xFFFFUL);
	else
		E1000_WRITE_ICH_FLASH_REG16(hw, ICH_FLASH_HSFSTS,
		    hsfsts.regval);
	/*
	 * Either we should have a hardware SPI cycle in progress bit to
	 * check against, in order to start a new cycle or FDONE bit should
	 * be changed in the hardware so that it is 1 after hardware reset,
	 * which can then be used as an indication whether a cycle is in
	 * progress or has been completed .. we should also have some
	 * software semaphore mechanism to guard FDONE or the cycle in
	 * progress bit so that two threads access to those bits can be
	 * sequentiallized or a way so that 2 threads dont start the cycle at
	 * the same time
	 */

	if (hsfsts.hsf_status.flcinprog == 0) {
		/*
		 * There is no cycle running at present, so we can start a
		 * cycle
		 */
		/* Begin by setting Flash Cycle Done. */
		hsfsts.hsf_status.flcdone = 1;
		if (hw->mac_type >= em_pch_spt)
			E1000_WRITE_ICH_FLASH_REG32(hw, ICH_FLASH_HSFSTS,
			    hsfsts.regval & 0xFFFFUL);
		else
			E1000_WRITE_ICH_FLASH_REG16(hw, ICH_FLASH_HSFSTS,
			    hsfsts.regval);
		error = E1000_SUCCESS;
	} else {
		/*
		 * otherwise poll for sometime so the current cycle has a
		 * chance to end before giving up.
		 */
		for (i = 0; i < ICH_FLASH_COMMAND_TIMEOUT; i++) {
			if (hw->mac_type >= em_pch_spt)
				hsfsts.regval = E1000_READ_ICH_FLASH_REG32(
				    hw, ICH_FLASH_HSFSTS) & 0xFFFFUL;
			else
				hsfsts.regval = E1000_READ_ICH_FLASH_REG16(
				    hw, ICH_FLASH_HSFSTS);
			if (hsfsts.hsf_status.flcinprog == 0) {
				error = E1000_SUCCESS;
				break;
			}
			usec_delay(1);
		}
		if (error == E1000_SUCCESS) {
			/*
			 * Successful in waiting for previous cycle to
			 * timeout, now set the Flash Cycle Done.
			 */
			hsfsts.hsf_status.flcdone = 1;
			if (hw->mac_type >= em_pch_spt)
				E1000_WRITE_ICH_FLASH_REG32(hw,
				    ICH_FLASH_HSFSTS, hsfsts.regval & 0xFFFFUL);
			else
				E1000_WRITE_ICH_FLASH_REG16(hw,
				    ICH_FLASH_HSFSTS, hsfsts.regval);
		} else {
			DEBUGOUT("Flash controller busy, cannot get access");
		}
	}
	return error;
}

static int32_t
em_ich8_flash_cycle(struct em_hw *hw, uint32_t timeout)
{
	union ich8_hws_flash_ctrl hsflctl;
	union ich8_hws_flash_status hsfsts;
	int32_t  error = E1000_ERR_EEPROM;
	uint32_t i = 0;

	/* Start a cycle by writing 1 in Flash Cycle Go in Hw Flash Control */
	if (hw->mac_type >= em_pch_spt)
		hsflctl.regval = E1000_READ_ICH_FLASH_REG32(hw,
		    ICH_FLASH_HSFSTS) >> 16;
	else
		hsflctl.regval = E1000_READ_ICH_FLASH_REG16(hw,
		    ICH_FLASH_HSFCTL);
	hsflctl.hsf_ctrl.flcgo = 1;

	if (hw->mac_type >= em_pch_spt)
		E1000_WRITE_ICH_FLASH_REG32(hw, ICH_FLASH_HSFSTS,
		    (uint32_t)hsflctl.regval << 16);
	else
		E1000_WRITE_ICH_FLASH_REG16(hw, ICH_FLASH_HSFCTL,
		    hsflctl.regval);

	/* wait till FDONE bit is set to 1 */
	do {
		if (hw->mac_type >= em_pch_spt)
			hsfsts.regval = E1000_READ_ICH_FLASH_REG32(hw,
			    ICH_FLASH_HSFSTS) & 0xFFFFUL;
		else
			hsfsts.regval = E1000_READ_ICH_FLASH_REG16(hw,
			    ICH_FLASH_HSFSTS);
		if (hsfsts.hsf_status.flcdone == 1)
			break;
		usec_delay(1);
		i++;
	} while (i < timeout);
	if (hsfsts.hsf_status.flcdone == 1 && hsfsts.hsf_status.flcerr == 0) {
		error = E1000_SUCCESS;
	}
	return error;
}

static int32_t
em_read_ich8_data(struct em_hw *hw, uint32_t index, uint32_t size,
    uint16_t *data)
{
	union ich8_hws_flash_status hsfsts;
	union ich8_hws_flash_ctrl hsflctl;
	uint32_t flash_linear_address;
	uint32_t flash_data = 0;
	int32_t  error = -E1000_ERR_EEPROM;
	int32_t  count = 0;
	DEBUGFUNC("em_read_ich8_data");

	if (size < 1 || size > 2 || data == 0x0 ||
	    index > ICH_FLASH_LINEAR_ADDR_MASK)
		return error;

	flash_linear_address = (ICH_FLASH_LINEAR_ADDR_MASK & index) +
	    hw->flash_base_addr;

	do {
		usec_delay(1);
		/* Steps */
		error = em_ich8_cycle_init(hw);
		if (error != E1000_SUCCESS)
			break;

		hsflctl.regval = E1000_READ_ICH_FLASH_REG16(hw,
		    ICH_FLASH_HSFCTL);
		/* 0b/1b corresponds to 1 or 2 byte size, respectively. */
		hsflctl.hsf_ctrl.fldbcount = size - 1;
		hsflctl.hsf_ctrl.flcycle = ICH_CYCLE_READ;
		E1000_WRITE_ICH_FLASH_REG16(hw, ICH_FLASH_HSFCTL,
		    hsflctl.regval);
		/*
		 * Write the last 24 bits of index into Flash Linear address
		 * field in Flash Address
		 */
		/* TODO: TBD maybe check the index against the size of flash */

		E1000_WRITE_ICH_FLASH_REG32(hw, ICH_FLASH_FADDR,
		    flash_linear_address);

		error = em_ich8_flash_cycle(hw, ICH_FLASH_COMMAND_TIMEOUT);
		/*
		 * Check if FCERR is set to 1, if set to 1, clear it and try
		 * the whole sequence a few more times, else read in (shift
		 * in) the Flash Data0, the order is least significant byte
		 * first msb to lsb
		 */
		if (error == E1000_SUCCESS) {
			flash_data = E1000_READ_ICH_FLASH_REG(hw,
			    ICH_FLASH_FDATA0);
			if (size == 1) {
				*data = (uint8_t) (flash_data & 0x000000FF);
			} else if (size == 2) {
				*data = (uint16_t) (flash_data & 0x0000FFFF);
			}
			break;
		} else {
			/*
			 * If we've gotten here, then things are probably
			 * completely hosed, but if the error condition is
			 * detected, it won't hurt to give it another
			 * try...ICH_FLASH_CYCLE_REPEAT_COUNT times.
			 */
			hsfsts.regval = E1000_READ_ICH_FLASH_REG16(hw,
			    ICH_FLASH_HSFSTS);
			if (hsfsts.hsf_status.flcerr == 1) {
				/* Repeat for some time before giving up. */
				continue;
			} else if (hsfsts.hsf_status.flcdone == 0) {
				DEBUGOUT("Timeout error - flash cycle did not"
				    " complete.");
				break;
			}
		}
	} while (count++ < ICH_FLASH_CYCLE_REPEAT_COUNT);

	return error;
}

static int32_t
em_read_ich8_data32(struct em_hw *hw, uint32_t offset, uint32_t *data)
{
	union ich8_hws_flash_status hsfsts;
	union ich8_hws_flash_ctrl hsflctl;
	uint32_t flash_linear_address;
	int32_t  error = -E1000_ERR_EEPROM;
	uint32_t  count = 0;
	DEBUGFUNC("em_read_ich8_data32");

	if (hw->mac_type < em_pch_spt)
		return error;
	if (offset > ICH_FLASH_LINEAR_ADDR_MASK)
		return error;
	flash_linear_address = (ICH_FLASH_LINEAR_ADDR_MASK & offset) +
	    hw->flash_base_addr;

	do {
		usec_delay(1);
		/* Steps */
		error = em_ich8_cycle_init(hw);
		if (error != E1000_SUCCESS)
			break;

		/* 32 bit accesses in SPT. */
		hsflctl.regval = E1000_READ_ICH_FLASH_REG32(hw,
		    ICH_FLASH_HSFSTS) >> 16;

		hsflctl.hsf_ctrl.fldbcount = sizeof(uint32_t) - 1;
		hsflctl.hsf_ctrl.flcycle = ICH_CYCLE_READ;

		E1000_WRITE_ICH_FLASH_REG32(hw, ICH_FLASH_HSFSTS,
		    (uint32_t)hsflctl.regval << 16);
		/*
		 * Write the last 24 bits of offset into Flash Linear address
		 * field in Flash Address
		 */
		/* TODO: TBD maybe check the offset against the size of flash */

		E1000_WRITE_ICH_FLASH_REG32(hw, ICH_FLASH_FADDR,
		    flash_linear_address);

		error = em_ich8_flash_cycle(hw, ICH_FLASH_COMMAND_TIMEOUT);
		/*
		 * Check if FCERR is set to 1, if set to 1, clear it and try
		 * the whole sequence a few more times, else read in (shift
		 * in) the Flash Data0, the order is least significant byte
		 * first msb to lsb
		 */
		if (error == E1000_SUCCESS) {
			(*data) = (uint32_t)E1000_READ_ICH_FLASH_REG32(hw,
			    ICH_FLASH_FDATA0);
			break;
		} else {
			/*
			 * If we've gotten here, then things are probably
			 * completely hosed, but if the error condition is
			 * detected, it won't hurt to give it another
			 * try...ICH_FLASH_CYCLE_REPEAT_COUNT times.
			 */
			hsfsts.regval = E1000_READ_ICH_FLASH_REG16(hw,
			    ICH_FLASH_HSFSTS);
			if (hsfsts.hsf_status.flcerr == 1) {
				/* Repeat for some time before giving up. */
				continue;
			} else if (hsfsts.hsf_status.flcdone == 0) {
				DEBUGOUT("Timeout error - flash cycle did not"
				    " complete.");
				break;
			}
		}
	} while (count++ < ICH_FLASH_CYCLE_REPEAT_COUNT);

	return error;
}

static int32_t
em_read_ich8_byte(struct em_hw *hw, uint32_t index, uint8_t *data)
{
	int32_t  status = E1000_SUCCESS;
	uint16_t word = 0;

	if (hw->mac_type >= em_pch_spt)
		return -E1000_ERR_EEPROM;
	else
		status = em_read_ich8_data(hw, index, 1, &word);
	if (status == E1000_SUCCESS) {
		*data = (uint8_t) word;
	}
	return status;
}

static int32_t
em_read_ich8_dword(struct em_hw *hw, uint32_t index, uint32_t *data)
{
	int32_t status = E1000_SUCCESS;
	status = em_read_ich8_data32(hw, index, data);
	return status;
}

static int32_t
em_read_ich8_word(struct em_hw *hw, uint32_t index, uint16_t *data)
{
	int32_t status = E1000_SUCCESS;
	status = em_read_ich8_data(hw, index, 2, data);
	return status;
}

static int32_t
em_read_invm_i210(struct em_hw *hw, uint16_t offset, uint16_t words,
    uint16_t *data)
{
	int32_t  ret_val = E1000_SUCCESS;

	switch (offset)
	{
	case EEPROM_MAC_ADDR_WORD0:
	case EEPROM_MAC_ADDR_WORD1:
	case EEPROM_MAC_ADDR_WORD2:
		/* Generate random MAC address if there's none. */
		ret_val = em_read_invm_word_i210(hw, offset, data);
		if (ret_val != E1000_SUCCESS) {
			DEBUGOUT("MAC Addr not found in iNVM\n");
			*data = 0xFFFF;
			ret_val = E1000_SUCCESS;
		}
		break;
	case EEPROM_INIT_CONTROL2_REG:
		ret_val = em_read_invm_word_i210(hw, offset, data);
		if (ret_val != E1000_SUCCESS) {
			*data = NVM_INIT_CTRL_2_DEFAULT_I211;
			ret_val = E1000_SUCCESS;
		}
		break;
	case EEPROM_INIT_CONTROL4_REG:
		ret_val = em_read_invm_word_i210(hw, offset, data);
		if (ret_val != E1000_SUCCESS) {
			*data = NVM_INIT_CTRL_4_DEFAULT_I211;
			ret_val = E1000_SUCCESS;
		}
		break;
	case EEPROM_LED_1_CFG:
		ret_val = em_read_invm_word_i210(hw, offset, data);
		if (ret_val != E1000_SUCCESS) {
			*data = NVM_LED_1_CFG_DEFAULT_I211;
			ret_val = E1000_SUCCESS;
		}
		break;
	case EEPROM_LED_0_2_CFG:
		ret_val = em_read_invm_word_i210(hw, offset, data);
		if (ret_val != E1000_SUCCESS) {
			*data = NVM_LED_0_2_CFG_DEFAULT_I211;
			ret_val = E1000_SUCCESS;
		}
		break;
	case EEPROM_ID_LED_SETTINGS:
		ret_val = em_read_invm_word_i210(hw, offset, data);
		if (ret_val != E1000_SUCCESS) {
			*data = ID_LED_RESERVED_FFFF;
			ret_val = E1000_SUCCESS;
		}
		break;
	default:
		DEBUGOUT1("NVM word 0x%02x is not mapped.\n", offset);
		*data = NVM_RESERVED_WORD;
		break;
	}

	return ret_val;
}

static int32_t
em_read_invm_word_i210(struct em_hw *hw, uint16_t address, uint16_t *data)
{
	int32_t  error = -E1000_NOT_IMPLEMENTED;
	uint32_t invm_dword;
	uint16_t i;
	uint8_t record_type, word_address;

	for (i = 0; i < INVM_SIZE; i++) {
		invm_dword = EM_READ_REG(hw, E1000_INVM_DATA_REG(i));
		/* Get record type */
		record_type = INVM_DWORD_TO_RECORD_TYPE(invm_dword);
		if (record_type == INVM_UNINITIALIZED_STRUCTURE)
			break;
		if (record_type == INVM_CSR_AUTOLOAD_STRUCTURE)
			i += INVM_CSR_AUTOLOAD_DATA_SIZE_IN_DWORDS;
		if (record_type == INVM_RSA_KEY_SHA256_STRUCTURE)
			i += INVM_RSA_KEY_SHA256_DATA_SIZE_IN_DWORDS;
		if (record_type == INVM_WORD_AUTOLOAD_STRUCTURE) {
			word_address = INVM_DWORD_TO_WORD_ADDRESS(invm_dword);
			if (word_address == address) {
				*data = INVM_DWORD_TO_WORD_DATA(invm_dword);
				error = E1000_SUCCESS;
				break;
			}
		}
	}

	return error;
}

static int32_t
em_init_lcd_from_nvm_config_region(struct em_hw *hw, uint32_t cnf_base_addr,
    uint32_t cnf_size)
{
	uint32_t ret_val = E1000_SUCCESS;
	uint16_t word_addr, reg_data, reg_addr;
	uint16_t i;
	/* cnf_base_addr is in DWORD */
	word_addr = (uint16_t) (cnf_base_addr << 1);

	/* cnf_size is returned in size of dwords */
	for (i = 0; i < cnf_size; i++) {
		ret_val =
		    em_read_eeprom(hw, (word_addr + i * 2), 1, &reg_data);
		if (ret_val)
			return ret_val;

		ret_val =
		    em_read_eeprom(hw, (word_addr + i * 2 + 1), 1, &reg_addr);
		if (ret_val)
			return ret_val;

		ret_val = em_get_software_flag(hw);
		if (ret_val != E1000_SUCCESS)
			return ret_val;

		ret_val =
		    em_write_phy_reg_ex(hw, (uint32_t) reg_addr, reg_data);

		em_release_software_flag(hw);
	}

	return ret_val;
}

static int32_t
em_init_lcd_from_nvm(struct em_hw *hw)
{
	uint32_t reg_data, cnf_base_addr, cnf_size, ret_val, loop, sw_cfg_mask;
	if (hw->phy_type != em_phy_igp_3)
		return E1000_SUCCESS;

	/* Check if SW needs configure the PHY */
	if (hw->device_id == E1000_DEV_ID_ICH8_IGP_M_AMT ||
	    hw->device_id == E1000_DEV_ID_ICH8_IGP_M ||
	    hw->mac_type >= em_pchlan)
		sw_cfg_mask = FEXTNVM_SW_CONFIG_ICH8M;
	else
		sw_cfg_mask = FEXTNVM_SW_CONFIG;

	reg_data = E1000_READ_REG(hw, FEXTNVM);
	if (!(reg_data & sw_cfg_mask))
		return E1000_SUCCESS;

	/* Wait for basic configuration completes before proceeding */
	loop = 0;
	do {
		reg_data =
		    E1000_READ_REG(hw, STATUS) & E1000_STATUS_LAN_INIT_DONE;
		usec_delay(100);
		loop++;
	} while ((!reg_data) && (loop < 50));

	/* Clear the Init Done bit for the next init event */
	reg_data = E1000_READ_REG(hw, STATUS);
	reg_data &= ~E1000_STATUS_LAN_INIT_DONE;
	E1000_WRITE_REG(hw, STATUS, reg_data);
	/*
	 * Make sure HW does not configure LCD from PHY extended
	 * configuration before SW configuration
	 */
	reg_data = E1000_READ_REG(hw, EXTCNF_CTRL);
	if ((reg_data & E1000_EXTCNF_CTRL_LCD_WRITE_ENABLE) == 0x0000) {
		reg_data = E1000_READ_REG(hw, EXTCNF_SIZE);
		cnf_size = reg_data & E1000_EXTCNF_SIZE_EXT_PCIE_LENGTH;
		cnf_size >>= 16;
		if (cnf_size) {
			reg_data = E1000_READ_REG(hw, EXTCNF_CTRL);
			cnf_base_addr = reg_data & E1000_EXTCNF_CTRL_EXT_CNF_POINTER;
			/* cnf_base_addr is in DWORD */
			cnf_base_addr >>= 16;

			/* Configure LCD from extended configuration region. */
			ret_val = em_init_lcd_from_nvm_config_region(hw,
			    cnf_base_addr, cnf_size);
			if (ret_val)
				return ret_val;
		}
	}
	return E1000_SUCCESS;
}

static int32_t
em_set_pciex_completion_timeout(struct em_hw *hw)
{
	uint32_t gcr = E1000_READ_REG(hw, GCR);
	int32_t ret_val = E1000_SUCCESS;

	/* Only take action if timeout value is not set by system BIOS */
	if (gcr & E1000_GCR_CMPL_TMOUT_MASK)
		goto out;

	DEBUGOUT("PCIe completion timeout not set by system BIOS.");

	/*
	 * If capabilities version is type 1 we can write the
	 * timeout of 10ms to 200ms through the GCR register
	 */

	if (!(gcr & E1000_GCR_CAP_VER2)) {
		gcr |= E1000_GCR_CMPL_TMOUT_10ms;
		DEBUGOUT("PCIe capability version 1 detected, setting \
		    completion timeout to 10ms.");
		goto out;
	}

	/*
	 * For version 2 capabilities we need to write the config space
	 * directly in order to set the completion timeout value for
	 * 16ms to 55ms
	 *
	 * XXX: Implement em_*_pcie_cap_reg() first.
	 */
#if 0
	ret_val = em_read_pcie_cap_reg(hw, PCIE_DEVICE_CONTROL2,
	    &pciex_devctl2);

	if (ret_val)
		goto out;

	pciex_devctl2 |= PCIE_DEVICE_CONTROL2_16ms;

	ret_val = em_write_pcie_cap_reg(hw, PCIE_DEVICE_CONTROL2,
	    &pciex_devctl2); 
#endif

out:

	/* Disable completion timeout resend */
	gcr &= ~E1000_GCR_CMPL_TMOUT_RESEND;

	DEBUGOUT("PCIe completion timeout resend disabled.");

	E1000_WRITE_REG(hw, GCR, gcr);
	return ret_val;
}

static int32_t
em_set_mdio_slow_mode_hv(struct em_hw *hw)
{
	int32_t ret_val;
	uint16_t data;
	DEBUGFUNC("em_set_mdio_slow_mode_hv");

	ret_val = em_read_phy_reg(hw, HV_KMRN_MODE_CTRL, &data);
	if (ret_val)
		return ret_val;

	data |= HV_KMRN_MDIO_SLOW;

	ret_val = em_write_phy_reg(hw, HV_KMRN_MODE_CTRL, data);

	return ret_val;
}

static int32_t
em_hv_phy_workarounds_ich8lan(struct em_hw *hw)
{
	int32_t ret_val = E1000_SUCCESS;
	uint16_t phy_data;
	uint16_t swfw;
	DEBUGFUNC("em_hv_phy_workarounds_ich8lan");

	if (hw->mac_type != em_pchlan)
		goto out;

	swfw = E1000_SWFW_PHY0_SM;

	/* Set MDIO slow mode before any other MDIO access */
	if (hw->phy_type == em_phy_82577 ||
	    hw->phy_type == em_phy_82578) {
		ret_val = em_set_mdio_slow_mode_hv(hw);
		if (ret_val)
			goto out;
	}

	/* Hanksville M Phy init for IEEE. */
	if ((hw->revision_id == 2) &&
	    (hw->phy_type == em_phy_82577) &&
	    ((hw->phy_revision == 2) || (hw->phy_revision == 3))) {
		em_write_phy_reg(hw, 0x10, 0x8823);
		em_write_phy_reg(hw, 0x11, 0x0018);
		em_write_phy_reg(hw, 0x10, 0x8824);
		em_write_phy_reg(hw, 0x11, 0x0016);
		em_write_phy_reg(hw, 0x10, 0x8825);
		em_write_phy_reg(hw, 0x11, 0x001A);
		em_write_phy_reg(hw, 0x10, 0x888C);
		em_write_phy_reg(hw, 0x11, 0x0007);
		em_write_phy_reg(hw, 0x10, 0x888D);
		em_write_phy_reg(hw, 0x11, 0x0007);
		em_write_phy_reg(hw, 0x10, 0x888E);
		em_write_phy_reg(hw, 0x11, 0x0007);
		em_write_phy_reg(hw, 0x10, 0x8827);
		em_write_phy_reg(hw, 0x11, 0x0001);
		em_write_phy_reg(hw, 0x10, 0x8835);
		em_write_phy_reg(hw, 0x11, 0x0001);
		em_write_phy_reg(hw, 0x10, 0x8834);
		em_write_phy_reg(hw, 0x11, 0x0001);
		em_write_phy_reg(hw, 0x10, 0x8833);
		em_write_phy_reg(hw, 0x11, 0x0002);
	}

	if (((hw->phy_type == em_phy_82577) &&
	     ((hw->phy_revision == 1) || (hw->phy_revision == 2))) ||
	    ((hw->phy_type == em_phy_82578) && (hw->phy_revision == 1))) {
		/* Disable generation of early preamble */
		ret_val = em_write_phy_reg(hw, PHY_REG(769, 25), 0x4431);
		if (ret_val)
			goto out;

		/* Preamble tuning for SSC */
		ret_val = em_write_phy_reg(hw, PHY_REG(770, 16), 0xA204);
		if (ret_val)
			goto out;
	}

	if (hw->phy_type == em_phy_82578) {
		/*
		 * Return registers to default by doing a soft reset then
		 * writing 0x3140 to the control register.
		 */
		if (hw->phy_revision < 2) {
			em_read_phy_reg(hw, PHY_CTRL, &phy_data);
			em_write_phy_reg(hw, PHY_CTRL, phy_data | MII_CR_RESET);
			msec_delay(10);
			ret_val = em_write_phy_reg(hw, PHY_CTRL, 0x3140);
		}
	}

	if ((hw->revision_id == 2) &&
	    (hw->phy_type == em_phy_82577) &&
	    ((hw->phy_revision == 2) || (hw->phy_revision == 3))) {
		/*
		 * Workaround for OEM (GbE) not operating after reset -
		 * restart AN (twice)
		 */
		ret_val = em_write_phy_reg(hw, PHY_REG(0, 25), 0x0400);
		if (ret_val)
			goto out;
		ret_val = em_write_phy_reg(hw, PHY_REG(0, 25), 0x0400);
		if (ret_val)
			goto out;
	}

	/* Select page 0 */
	ret_val = em_swfw_sync_acquire(hw, swfw);
	if (ret_val)
		goto out;

	hw->phy_addr = 1;
	ret_val = em_write_phy_reg(hw, IGP01E1000_PHY_PAGE_SELECT, 0);
	em_swfw_sync_release(hw, swfw);
	if (ret_val)
		goto out;

	/* Workaround for link disconnects on a busy hub in half duplex */
	ret_val = em_read_phy_reg(hw,
	                                      PHY_REG(BM_PORT_CTRL_PAGE, 17),
	                                      &phy_data);
	if (ret_val)
		goto release;
	ret_val = em_write_phy_reg(hw,
	                                       PHY_REG(BM_PORT_CTRL_PAGE, 17),
	                                       phy_data & 0x00FF);
release:
out:
	return ret_val;
}

static int32_t
em_link_stall_workaround_hv(struct em_hw *hw)
{
	int32_t ret_val = E1000_SUCCESS;
	uint16_t phy_data;

	if (hw->phy_type != em_phy_82578)
		goto out;

	/* Do not apply workaround if in PHY loopback bit 14 set */
	em_read_phy_reg(hw, PHY_CTRL, &phy_data);
	if (phy_data & E1000_PHY_CTRL_LOOPBACK)
		goto out;

	/* check if link is up and at 1Gbps */
	ret_val = em_read_phy_reg(hw, BM_CS_STATUS, &phy_data);
	if (ret_val)
		goto out;

	phy_data &= BM_CS_STATUS_LINK_UP |
		    BM_CS_STATUS_RESOLVED |
		    BM_CS_STATUS_SPEED_MASK;

	if (phy_data != (BM_CS_STATUS_LINK_UP |
			 BM_CS_STATUS_RESOLVED |
			 BM_CS_STATUS_SPEED_1000))
		goto out;

	msec_delay(200);

	/* flush the packets in the fifo buffer */
	ret_val = em_write_phy_reg(hw, HV_MUX_DATA_CTRL,
	    HV_MUX_DATA_CTRL_GEN_TO_MAC | HV_MUX_DATA_CTRL_FORCE_SPEED);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, HV_MUX_DATA_CTRL,
	    HV_MUX_DATA_CTRL_GEN_TO_MAC);

out:
	return ret_val;
}

static int32_t
em_k1_gig_workaround_hv(struct em_hw *hw, boolean_t link)
{
	int32_t ret_val;
	uint16_t phy_data;
	boolean_t k1_enable;

	DEBUGFUNC("em_k1_gig_workaround_hv");

	if (hw->mac_type != em_pchlan)
		return E1000_SUCCESS;

	ret_val = em_read_eeprom_ich8(hw, E1000_NVM_K1_CONFIG, 1, &phy_data);
	if (ret_val)
		return ret_val;

	k1_enable = phy_data & E1000_NVM_K1_ENABLE ? TRUE : FALSE;

	/* Disable K1 when link is 1Gbps, otherwise use the NVM setting */
	if (link) {
		if (hw->phy_type == em_phy_82578) {
			ret_val = em_read_phy_reg(hw, BM_CS_STATUS,
			    &phy_data);
			if (ret_val)
				return ret_val;

			phy_data &= BM_CS_STATUS_LINK_UP |
				    BM_CS_STATUS_RESOLVED |
				    BM_CS_STATUS_SPEED_MASK;

			if (phy_data == (BM_CS_STATUS_LINK_UP |
					 BM_CS_STATUS_RESOLVED |
					 BM_CS_STATUS_SPEED_1000))
				k1_enable = FALSE;
		}

		if (hw->phy_type == em_phy_82577) {
			ret_val = em_read_phy_reg(hw, HV_M_STATUS,
			    &phy_data);
			if (ret_val)
				return ret_val;

			phy_data &= HV_M_STATUS_LINK_UP |
				    HV_M_STATUS_AUTONEG_COMPLETE |
				    HV_M_STATUS_SPEED_MASK;

			if (phy_data == (HV_M_STATUS_LINK_UP |
					 HV_M_STATUS_AUTONEG_COMPLETE |
					 HV_M_STATUS_SPEED_1000))
				k1_enable = FALSE;
		}

		/* Link stall fix for link up */
		ret_val = em_write_phy_reg(hw, PHY_REG(770, 19),
		    0x0100);
		if (ret_val)
			return ret_val;

	} else {
		/* Link stall fix for link down */
		ret_val = em_write_phy_reg(hw, PHY_REG(770, 19),
		    0x4100);
		if (ret_val)
			return ret_val;
	}

	ret_val = em_configure_k1_ich8lan(hw, k1_enable);

	return ret_val;
}

static int32_t
em_k1_workaround_lv(struct em_hw *hw)
{
	int32_t ret_val;
	uint16_t phy_data;
	uint32_t mac_reg;

	ret_val = em_read_phy_reg(hw, BM_CS_STATUS, &phy_data);
	if (ret_val)
		return ret_val;

	if ((phy_data & (HV_M_STATUS_LINK_UP | HV_M_STATUS_AUTONEG_COMPLETE))
	    == (HV_M_STATUS_LINK_UP | HV_M_STATUS_AUTONEG_COMPLETE)) {
		mac_reg = E1000_READ_REG(hw, FEXTNVM4);
		mac_reg &= ~E1000_FEXTNVM4_BEACON_DURATION_MASK;

		if (phy_data & HV_M_STATUS_SPEED_1000)
			mac_reg |= E1000_FEXTNVM4_BEACON_DURATION_8USEC;
		else
			mac_reg |= E1000_FEXTNVM4_BEACON_DURATION_16USEC;

		E1000_WRITE_REG(hw, FEXTNVM4, mac_reg);
	}
	
	return E1000_SUCCESS;
}

static int32_t
em_k1_workaround_lpt_lp(struct em_hw *hw, boolean_t link)
{
	uint32_t fextnvm6 = E1000_READ_REG(hw, FEXTNVM6);
	uint32_t status = E1000_READ_REG(hw, STATUS);
	int32_t ret_val = E1000_SUCCESS;
	uint16_t reg;

	if (link && (status & E1000_STATUS_SPEED_1000)) {
		ret_val = em_read_kmrn_reg(hw, E1000_KMRNCTRLSTA_K1_CONFIG,
		    &reg);
		if (ret_val)
			return ret_val;

		ret_val = em_write_kmrn_reg(hw, E1000_KMRNCTRLSTA_K1_CONFIG,
		    reg & ~E1000_KMRNCTRLSTA_K1_ENABLE);
		if (ret_val)
			return ret_val;

		usec_delay(10);

		E1000_WRITE_REG(hw, FEXTNVM6,
				fextnvm6 | E1000_FEXTNVM6_REQ_PLL_CLK);

		ret_val = em_write_kmrn_reg(hw, E1000_KMRNCTRLSTA_K1_CONFIG,
		    reg);
	} else {
		/* clear FEXTNVM6 bit 8 on link down or 10/100 */
		fextnvm6 &= ~E1000_FEXTNVM6_REQ_PLL_CLK;

		if (!link || ((status & E1000_STATUS_SPEED_100) &&
			      (status & E1000_STATUS_FD)))
			goto update_fextnvm6;

		ret_val = em_read_phy_reg(hw, I217_INBAND_CTRL, &reg);
		if (ret_val)
			return ret_val;

		/* Clear link status transmit timeout */
		reg &= ~I217_INBAND_CTRL_LINK_STAT_TX_TIMEOUT_MASK;

		if (status & E1000_STATUS_SPEED_100) {
			/* Set inband Tx timeout to 5x10us for 100Half */
			reg |= 5 << I217_INBAND_CTRL_LINK_STAT_TX_TIMEOUT_SHIFT;

			/* Do not extend the K1 entry latency for 100Half */
			fextnvm6 &= ~E1000_FEXTNVM6_ENABLE_K1_ENTRY_CONDITION;
		} else {
			/* Set inband Tx timeout to 50x10us for 10Full/Half */
			reg |= 50 <<
			       I217_INBAND_CTRL_LINK_STAT_TX_TIMEOUT_SHIFT;

			/* Extend the K1 entry latency for 10 Mbps */
			fextnvm6 |= E1000_FEXTNVM6_ENABLE_K1_ENTRY_CONDITION;
		}

		ret_val = em_write_phy_reg(hw, I217_INBAND_CTRL, reg);
		if (ret_val)
			return ret_val;

update_fextnvm6:
		E1000_WRITE_REG(hw, FEXTNVM6, fextnvm6);
	}

	return ret_val;

}

static void
em_gate_hw_phy_config_ich8lan(struct em_hw *hw, boolean_t gate)
{
       uint32_t extcnf_ctrl;

       DEBUGFUNC("em_gate_hw_phy_config_ich8lan");

       if (hw->mac_type != em_pch2lan)
               return;

       extcnf_ctrl = E1000_READ_REG(hw, EXTCNF_CTRL);

       if (gate)
               extcnf_ctrl |= E1000_EXTCNF_CTRL_GATE_PHY_CFG;
       else
               extcnf_ctrl &= ~E1000_EXTCNF_CTRL_GATE_PHY_CFG;

       E1000_WRITE_REG(hw, EXTCNF_CTRL, extcnf_ctrl);
}

static int32_t
em_configure_k1_ich8lan(struct em_hw *hw, boolean_t k1_enable)
{
	int32_t ret_val = E1000_SUCCESS;
	uint32_t ctrl_reg = 0;
	uint32_t ctrl_ext = 0;
	uint32_t reg = 0;
	uint16_t kmrn_reg = 0;

	ret_val = em_read_kmrn_reg(hw, E1000_KMRNCTRLSTA_K1_CONFIG,
	    &kmrn_reg);
	if (ret_val)
		goto out;

	if (k1_enable)
		kmrn_reg |= E1000_KMRNCTRLSTA_K1_ENABLE;
	else
		kmrn_reg &= ~E1000_KMRNCTRLSTA_K1_ENABLE;

	ret_val = em_write_kmrn_reg(hw, E1000_KMRNCTRLSTA_K1_CONFIG,
	    kmrn_reg);
	if (ret_val)
		goto out;

	usec_delay(20);
	ctrl_ext = E1000_READ_REG(hw, CTRL_EXT);
	ctrl_reg = E1000_READ_REG(hw, CTRL);

	reg = ctrl_reg & ~(E1000_CTRL_SPD_1000 | E1000_CTRL_SPD_100);
	reg |= E1000_CTRL_FRCSPD;
	E1000_WRITE_REG(hw, CTRL, reg);

	E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext | E1000_CTRL_EXT_SPD_BYPS);
	usec_delay(20);
	E1000_WRITE_REG(hw, CTRL, ctrl_reg);
	E1000_WRITE_REG(hw, CTRL_EXT, ctrl_ext);
	usec_delay(20);

out:
	return ret_val;
}

static int32_t
em_lv_phy_workarounds_ich8lan(struct em_hw *hw)
{
       int32_t ret_val = E1000_SUCCESS;
       uint16_t swfw;

       DEBUGFUNC("e1000_lv_phy_workarounds_ich8lan");

       if (hw->mac_type != em_pch2lan)
               goto out;

       /* Set MDIO slow mode before any other MDIO access */
       ret_val = em_set_mdio_slow_mode_hv(hw);

       swfw = E1000_SWFW_PHY0_SM;
       ret_val = em_swfw_sync_acquire(hw, swfw);
       if (ret_val)
               goto out;
       ret_val = em_write_phy_reg(hw, I82579_EMI_ADDR,
                                              I82579_MSE_THRESHOLD);
       if (ret_val)
               goto release;
       /* set MSE higher to enable link to stay up when noise is high */
       ret_val = em_write_phy_reg(hw, I82579_EMI_DATA,
                                              0x0034);
       if (ret_val)
               goto release;
       ret_val = em_write_phy_reg(hw, I82579_EMI_ADDR,
                                              I82579_MSE_LINK_DOWN);
       if (ret_val)
               goto release;
       /* drop link after 5 times MSE threshold was reached */
       ret_val = em_write_phy_reg(hw, I82579_EMI_DATA,
                                              0x0005);
release:
       em_swfw_sync_release(hw, swfw);

out:
       return ret_val;
}

static int32_t
em_set_eee_i350(struct em_hw *hw) 
{
	int32_t ret_val = E1000_SUCCESS;
	uint32_t ipcnfg, eeer;

	if ((hw->mac_type < em_i350) ||
	    (hw->media_type != em_media_type_copper))
		goto out;
	ipcnfg = EM_READ_REG(hw, E1000_IPCNFG);
	eeer = EM_READ_REG(hw, E1000_EEER);

	if (hw->eee_enable) {
		ipcnfg |= (E1000_IPCNFG_EEE_1G_AN | E1000_IPCNFG_EEE_100M_AN);
		eeer |= (E1000_EEER_TX_LPI_EN | E1000_EEER_RX_LPI_EN |
		    E1000_EEER_LPI_FC);
	} else {
		ipcnfg &= ~(E1000_IPCNFG_EEE_1G_AN | E1000_IPCNFG_EEE_100M_AN);
		eeer &= ~(E1000_EEER_TX_LPI_EN | E1000_EEER_RX_LPI_EN |
		    E1000_EEER_LPI_FC);
	}
	EM_WRITE_REG(hw, E1000_IPCNFG, ipcnfg);
	EM_WRITE_REG(hw, E1000_EEER, eeer);
	EM_READ_REG(hw, E1000_IPCNFG);
	EM_READ_REG(hw, E1000_EEER);
out:
	return ret_val;
}

static int32_t
em_set_eee_pchlan(struct em_hw *hw)
{
       int32_t ret_val = E1000_SUCCESS;
       uint16_t phy_reg;

       DEBUGFUNC("em_set_eee_pchlan");

       if (hw->phy_type != em_phy_82579 &&
	   hw->phy_type != em_phy_i217)
               goto out;

       ret_val = em_read_phy_reg(hw, I82579_LPI_CTRL, &phy_reg);
       if (ret_val)
               goto out;

       if (hw->eee_enable)
               phy_reg &= ~I82579_LPI_CTRL_ENABLE_MASK;
       else
               phy_reg |= I82579_LPI_CTRL_ENABLE_MASK;

       ret_val = em_write_phy_reg(hw, I82579_LPI_CTRL, phy_reg);
out:
       return ret_val;
}

static int32_t
em_initialize_M88E1512_phy(struct em_hw *hw)
{
	int32_t ret_val = E1000_SUCCESS;

	DEBUGFUNC("e1000_initialize_M88E1512_phy");

	/* Check if this is correct PHY. */
	if (hw->phy_id != M88E1512_E_PHY_ID)
		goto out;

	/* Switch to PHY page 0xFF. */
	ret_val = em_write_phy_reg(hw, M88E1543_PAGE_ADDR, 0x00FF);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_2, 0x214B);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_1, 0x2144);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_2, 0x0C28);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_1, 0x2146);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_2, 0xB233);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_1, 0x214D);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_2, 0xCC0C);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_1, 0x2159);
	if (ret_val)
		goto out;

	/* Switch to PHY page 0xFB. */
	ret_val = em_write_phy_reg(hw, M88E1543_PAGE_ADDR, 0x00FB);
	if (ret_val)
		goto out;

	ret_val = em_write_phy_reg(hw, M88E1512_CFG_REG_3, 0x000D);
	if (ret_val)
		goto out;

	/* Switch to PHY page 0x12. */
	ret_val = em_write_phy_reg(hw, M88E1543_PAGE_ADDR, 0x12);
	if (ret_val)
		goto out;

	/* Change mode to SGMII-to-Copper */
	ret_val = em_write_phy_reg(hw, M88E1512_MODE, 0x8001);
	if (ret_val)
		goto out;

	/* Return the PHY to page 0. */
	ret_val = em_write_phy_reg(hw, M88E1543_PAGE_ADDR, 0);
	if (ret_val)
		goto out;

	ret_val = em_phy_hw_reset(hw);
	if (ret_val) {
		DEBUGOUT("Error committing the PHY changes\n");
		return ret_val;
	}

	msec_delay(1000);
out:
	return ret_val;
}

static uint32_t
em_translate_82542_register(uint32_t reg)
{
	/*
	 * Some of the 82542 registers are located at different
	 * offsets than they are in newer adapters.
	 * Despite the difference in location, the registers
	 * function in the same manner.
	 */
	switch (reg) {
	case E1000_RA:
		reg = 0x00040;
		break;
	case E1000_RDTR:
		reg = 0x00108;
		break;
	case E1000_RDBAL(0):
		reg = 0x00110;
		break;
	case E1000_RDBAH(0):
		reg = 0x00114;
		break;
	case E1000_RDLEN(0):
		reg = 0x00118;
		break;
	case E1000_RDH(0):
		reg = 0x00120;
		break;
	case E1000_RDT(0):
		reg = 0x00128;
		break;
	case E1000_RDBAL(1):
		reg = 0x00138;
		break;
	case E1000_RDBAH(1):
		reg = 0x0013C;
		break;
	case E1000_RDLEN(1):
		reg = 0x00140;
		break;
	case E1000_RDH(1):
		reg = 0x00148;
		break;
	case E1000_RDT(1):
		reg = 0x00150;
		break;
	case E1000_FCRTH:
		reg = 0x00160;
		break;
	case E1000_FCRTL:
		reg = 0x00168;
		break;
	case E1000_MTA:
		reg = 0x00200;
		break;
	case E1000_TDBAL(0):
		reg = 0x00420;
		break;
	case E1000_TDBAH(0):
		reg = 0x00424;
		break;
	case E1000_TDLEN(0):
		reg = 0x00428;
		break;
	case E1000_TDH(0):
		reg = 0x00430;
		break;
	case E1000_TDT(0):
		reg = 0x00438;
		break;
	case E1000_TIDV:
		reg = 0x00440;
		break;
	case E1000_VFTA:
		reg = 0x00600;
		break;
	case E1000_TDFH:
		reg = 0x08010;
		break;
	case E1000_TDFT:
		reg = 0x08018;
		break;
	default:
		break;
	}

	return (reg);
}

static int
em_hardware_init(struct em_softc *sc)
{
	uint32_t ret_val;
	u_int16_t rx_buffer_size;

	INIT_DEBUGOUT("em_hardware_init: begin");
	if (sc->hw.mac_type >= em_pch_spt)
		em_flush_desc_rings(sc);
	/* Issue a global reset */
	em_reset_hw(&sc->hw);

	/* When hardware is reset, fifo_head is also reset */
	sc->tx_fifo_head = 0;

	/* Make sure we have a good EEPROM before we read from it */
	if (em_get_flash_presence_i210(&sc->hw) &&
	    em_validate_eeprom_checksum(&sc->hw) < 0) {
		/*
		 * Some PCIe parts fail the first check due to
		 * the link being in sleep state, call it again,
		 * if it fails a second time its a real issue.
		 */
		if (em_validate_eeprom_checksum(&sc->hw) < 0) {
			printf("lan: settings checksum of the card is wrong, going on (nothing is written to the card)");
		}
	}

	if (em_get_flash_presence_i210(&sc->hw) &&
	    em_read_part_num(&sc->hw, &(sc->part_num)) < 0) {
		printf("%s: EEPROM read error while reading part number\n",
		       DEVNAME(sc));
		return (EIO);
	}

	/* Set up smart power down as default off on newer adapters */
	if (!em_smart_pwr_down &&
	     (sc->hw.mac_type == em_82571 ||
	      sc->hw.mac_type == em_82572 ||
	      sc->hw.mac_type == em_82575 ||
	      sc->hw.mac_type == em_82576 ||
	      sc->hw.mac_type == em_82580 ||
	      sc->hw.mac_type == em_i210 ||
	      sc->hw.mac_type == em_i350 )) {
		uint16_t phy_tmp = 0;

		/* Speed up time to link by disabling smart power down */
		em_read_phy_reg(&sc->hw, IGP02E1000_PHY_POWER_MGMT, &phy_tmp);
		phy_tmp &= ~IGP02E1000_PM_SPD;
		em_write_phy_reg(&sc->hw, IGP02E1000_PHY_POWER_MGMT, phy_tmp);
	}


	/*
	 * These parameters control the automatic generation (Tx) and 
	 * response (Rx) to Ethernet PAUSE frames.
	 * - High water mark should allow for at least two frames to be
	 *   received after sending an XOFF.
	 * - Low water mark works best when it is very near the high water mark.
	 *   This allows the receiver to restart by sending XON when it has
	 *   drained a bit.  Here we use an arbitrary value of 1500 which will
	 *   restart after one full frame is pulled from the buffer.  There
	 *   could be several smaller frames in the buffer and if so they will
	 *   not trigger the XON until their total number reduces the buffer
	 *   by 1500.
	 * - The pause time is fairly large at 1000 x 512ns = 512 usec.
	 */
	rx_buffer_size = ((E1000_READ_REG(&sc->hw, PBA) & 0xffff) << 10 );

	sc->hw.fc_high_water = rx_buffer_size -
	    EM_ROUNDUP(sc->hw.max_frame_size, 1024);
	sc->hw.fc_low_water = sc->hw.fc_high_water - 1500;
	if (sc->hw.mac_type == em_80003es2lan)
		sc->hw.fc_pause_time = 0xFFFF;
	else
		sc->hw.fc_pause_time = 1000;
	sc->hw.fc_send_xon = TRUE;
	sc->hw.fc = E1000_FC_FULL;

	em_disable_aspm(sc);

	if ((ret_val = em_init_hw(sc)) != 0) {
		if (ret_val == E1000_DEFER_INIT) {
			INIT_DEBUGOUT("\nHardware Initialization Deferred ");
			return (EAGAIN);
		}
		printf("\n%s: Hardware Initialization Failed: %d\n",
		       DEVNAME(sc), ret_val);
		return (EIO);
	}

	em_check_for_link(&sc->hw);

	return (0);
}

static void
em_initialize_transmit_unit(struct em_softc *sc)
{
	u_int32_t	reg_tctl, reg_tipg = 0;
	u_int64_t	bus_addr;
	struct em_queue *que;

	INIT_DEBUGOUT("em_initialize_transmit_unit: begin");

	FOREACH_QUEUE(sc, que) {
		/* Setup the Base and Length of the Tx Descriptor Ring */
		bus_addr = que->tx.sc_tx_dma.dma_map->dm_segs[0].ds_addr;
		E1000_WRITE_REG(&sc->hw, TDLEN(que->me),
		    sc->sc_tx_slots *
		    sizeof(struct em_tx_desc));
		E1000_WRITE_REG(&sc->hw, TDBAH(que->me), (u_int32_t)(bus_addr >> 32));
		E1000_WRITE_REG(&sc->hw, TDBAL(que->me), (u_int32_t)bus_addr);

		/* Setup the HW Tx Head and Tail descriptor pointers */
		E1000_WRITE_REG(&sc->hw, TDT(que->me), 0);
		E1000_WRITE_REG(&sc->hw, TDH(que->me), 0);

		HW_DEBUGOUT2("Base = %x, Length = %x\n",
		    E1000_READ_REG(&sc->hw, TDBAL(que->me)),
		    E1000_READ_REG(&sc->hw, TDLEN(que->me)));

		/* Set the default values for the Tx Inter Packet Gap timer */
		switch (sc->hw.mac_type) {
		case em_82542_rev2_0:
		case em_82542_rev2_1:
			reg_tipg = DEFAULT_82542_TIPG_IPGT;
			reg_tipg |= DEFAULT_82542_TIPG_IPGR1 << E1000_TIPG_IPGR1_SHIFT;
			reg_tipg |= DEFAULT_82542_TIPG_IPGR2 << E1000_TIPG_IPGR2_SHIFT;
			break;
		case em_80003es2lan:
			reg_tipg = DEFAULT_82543_TIPG_IPGR1;
			reg_tipg |= DEFAULT_80003ES2LAN_TIPG_IPGR2 << E1000_TIPG_IPGR2_SHIFT;
			break;
		default:
			if (sc->hw.media_type == em_media_type_fiber ||
			    sc->hw.media_type == em_media_type_internal_serdes)
				reg_tipg = DEFAULT_82543_TIPG_IPGT_FIBER;
			else
				reg_tipg = DEFAULT_82543_TIPG_IPGT_COPPER;
			reg_tipg |= DEFAULT_82543_TIPG_IPGR1 << E1000_TIPG_IPGR1_SHIFT;
			reg_tipg |= DEFAULT_82543_TIPG_IPGR2 << E1000_TIPG_IPGR2_SHIFT;
		}


		E1000_WRITE_REG(&sc->hw, TIPG, reg_tipg);
		E1000_WRITE_REG(&sc->hw, TIDV, sc->tx_int_delay);
		if (sc->hw.mac_type >= em_82540)
			E1000_WRITE_REG(&sc->hw, TADV, sc->tx_abs_int_delay);

		/* Setup Transmit Descriptor Base Settings */
		que->tx.sc_txd_cmd = E1000_TXD_CMD_IFCS;

		if (sc->hw.mac_type == em_82575 || sc->hw.mac_type == em_82580 ||
		    sc->hw.mac_type == em_82576 ||
		    sc->hw.mac_type == em_i210 || sc->hw.mac_type == em_i350) {
			/* 82575/6 need to enable the TX queue and lack the IDE bit */
			reg_tctl = E1000_READ_REG(&sc->hw, TXDCTL(que->me));
			reg_tctl |= E1000_TXDCTL_QUEUE_ENABLE;
			E1000_WRITE_REG(&sc->hw, TXDCTL(que->me), reg_tctl);
		} else if (sc->tx_int_delay > 0)
			que->tx.sc_txd_cmd |= E1000_TXD_CMD_IDE;
	}

	/* Program the Transmit Control Register */
	reg_tctl = E1000_TCTL_PSP | E1000_TCTL_EN |
		   (E1000_COLLISION_THRESHOLD << E1000_CT_SHIFT);
	if (sc->hw.mac_type >= em_82571)
		reg_tctl |= E1000_TCTL_MULR;
	if (sc->link_duplex == FULL_DUPLEX)
		reg_tctl |= E1000_FDX_COLLISION_DISTANCE << E1000_COLD_SHIFT;
	else
		reg_tctl |= E1000_HDX_COLLISION_DISTANCE << E1000_COLD_SHIFT;
	/* This write will effectively turn on the transmit unit */
	E1000_WRITE_REG(&sc->hw, TCTL, reg_tctl);

	/* SPT Si errata workaround to avoid data corruption */

	if (sc->hw.mac_type == em_pch_spt) {
		uint32_t	reg_val;

		reg_val = EM_READ_REG(&sc->hw, E1000_IOSFPC);
		reg_val |= E1000_RCTL_RDMTS_HEX;
		EM_WRITE_REG(&sc->hw, E1000_IOSFPC, reg_val);

		reg_val = E1000_READ_REG(&sc->hw, TARC0);
		/* i218-i219 Specification Update 1.5.4.5 */
		reg_val &= ~E1000_TARC0_CB_MULTIQ_3_REQ;
		reg_val |= E1000_TARC0_CB_MULTIQ_2_REQ;
		E1000_WRITE_REG(&sc->hw, TARC0, reg_val);
	}
}

static void
em_initialize_receive_unit(struct em_softc *sc)
{
	struct em_queue *que;
	u_int32_t	reg_rctl;
	u_int32_t	reg_rxcsum;
	u_int32_t	reg_srrctl;
	u_int64_t	bus_addr;

	INIT_DEBUGOUT("em_initialize_receive_unit: begin");

	/* Make sure receives are disabled while setting up the descriptor ring */
	E1000_WRITE_REG(&sc->hw, RCTL, 0);

	/* Set the Receive Delay Timer Register */
	E1000_WRITE_REG(&sc->hw, RDTR, 
			sc->rx_int_delay | E1000_RDT_FPDB);

	if (sc->hw.mac_type >= em_82540) {
		if (sc->rx_int_delay)
			E1000_WRITE_REG(&sc->hw, RADV, sc->rx_abs_int_delay);

		/* Set the interrupt throttling rate.  Value is calculated
		 * as DEFAULT_ITR = 1/(MAX_INTS_PER_SEC * 256ns) */
		E1000_WRITE_REG(&sc->hw, ITR, DEFAULT_ITR);
	}

	/* Setup the Receive Control Register */
	reg_rctl = E1000_RCTL_EN | E1000_RCTL_BAM | E1000_RCTL_LBM_NO |
	    E1000_RCTL_RDMTS_HALF |
	    (sc->hw.mc_filter_type << E1000_RCTL_MO_SHIFT);

	if (sc->hw.tbi_compatibility_on == TRUE)
		reg_rctl |= E1000_RCTL_SBP;

	/*
	 * The i350 has a bug where it always strips the CRC whether
	 * asked to or not.  So ask for stripped CRC here and
	 * cope in rxeof
	 */
	if (sc->hw.mac_type == em_i210 || sc->hw.mac_type == em_i350)
		reg_rctl |= E1000_RCTL_SECRC;

	switch (sc->sc_rx_buffer_len) {
	default:
	case EM_RXBUFFER_2048:
		reg_rctl |= E1000_RCTL_SZ_2048;
		break;
	case EM_RXBUFFER_4096:
		reg_rctl |= E1000_RCTL_SZ_4096|E1000_RCTL_BSEX|E1000_RCTL_LPE;
		break;		  
	case EM_RXBUFFER_8192:
		reg_rctl |= E1000_RCTL_SZ_8192|E1000_RCTL_BSEX|E1000_RCTL_LPE;
		break;
	case EM_RXBUFFER_16384:
		reg_rctl |= E1000_RCTL_SZ_16384|E1000_RCTL_BSEX|E1000_RCTL_LPE;
		break;
	}

	if (sc->hw.max_frame_size != ETHER_MAX_LEN)
		reg_rctl |= E1000_RCTL_LPE;

	/* Enable 82543 Receive Checksum Offload for TCP and UDP */
	if (sc->hw.mac_type >= em_82543) {
		reg_rxcsum = E1000_READ_REG(&sc->hw, RXCSUM);
		reg_rxcsum |= (E1000_RXCSUM_IPOFL | E1000_RXCSUM_TUOFL);
		E1000_WRITE_REG(&sc->hw, RXCSUM, reg_rxcsum);
	}

	/*
	 * XXX TEMPORARY WORKAROUND: on some systems with 82573
	 * long latencies are observed, like Lenovo X60.
	 */
	if (sc->hw.mac_type == em_82573)
		E1000_WRITE_REG(&sc->hw, RDTR, 0x20);

	FOREACH_QUEUE(sc, que) {
		if (sc->num_queues > 1) {
			/*
			 * Disable Drop Enable for every queue, default has
			 * it enabled for queues > 0
			 */
			reg_srrctl = E1000_READ_REG(&sc->hw, SRRCTL(que->me));
			reg_srrctl &= ~E1000_SRRCTL_DROP_EN;
			E1000_WRITE_REG(&sc->hw, SRRCTL(que->me), reg_srrctl);
		}

		/* Setup the Base and Length of the Rx Descriptor Ring */
		bus_addr = que->rx.sc_rx_dma.dma_map->dm_segs[0].ds_addr;
		E1000_WRITE_REG(&sc->hw, RDLEN(que->me),
		    sc->sc_rx_slots * sizeof(*que->rx.sc_rx_desc_ring));
		E1000_WRITE_REG(&sc->hw, RDBAH(que->me), (u_int32_t)(bus_addr >> 32));
		E1000_WRITE_REG(&sc->hw, RDBAL(que->me), (u_int32_t)bus_addr);

		if (sc->hw.mac_type == em_82575 || sc->hw.mac_type == em_82580 ||
		    sc->hw.mac_type == em_82576 ||
		    sc->hw.mac_type == em_i210 || sc->hw.mac_type == em_i350) {
			/* 82575/6 need to enable the RX queue */
			uint32_t reg;
			reg = E1000_READ_REG(&sc->hw, RXDCTL(que->me));
			reg |= E1000_RXDCTL_QUEUE_ENABLE;
			E1000_WRITE_REG(&sc->hw, RXDCTL(que->me), reg);
		}
	}

	/* Enable Receives */
	E1000_WRITE_REG(&sc->hw, RCTL, reg_rctl);

	/* Setup the HW Rx Head and Tail Descriptor Pointers */
	FOREACH_QUEUE(sc, que) {
		E1000_WRITE_REG(&sc->hw, RDH(que->me), 0);
		E1000_WRITE_REG(&sc->hw, RDT(que->me), que->rx.sc_rx_desc_head);
	}
}

static void
em_disable_intr(struct em_softc *sc)
{
	/*
	 * The first version of 82542 had an errata where when link
	 * was forced it would stay up even if the cable was disconnected
	 * Sequence errors were used to detect the disconnect and then
	 * the driver would unforce the link.  This code is in the ISR.
	 * For this to work correctly the Sequence error interrupt had
	 * to be enabled all the time.
	 */
	if (sc->msix) {
		E1000_WRITE_REG(&sc->hw, EIMC, ~0);
		E1000_WRITE_REG(&sc->hw, EIAC, 0);
	} else if (sc->hw.mac_type == em_82542_rev2_0)
		E1000_WRITE_REG(&sc->hw, IMC, (0xffffffff & ~E1000_IMC_RXSEQ));
	else
		E1000_WRITE_REG(&sc->hw, IMC, 0xffffffff);
}

static void
em_write_pci_cfg(struct em_hw *hw, uint32_t reg, uint16_t *value)
{
	struct pci_attach_args *pa = &((struct em_osdep *)hw->back)->em_pa;
	pcireg_t val;

	val = pci_conf_read(pa->pa_pc, pa->pa_tag, reg & ~0x3);
	if (reg & 0x2) {
		val &= 0x0000ffff;
		val |= (*value << 16);
	} else {
		val &= 0xffff0000;
		val |= *value;
	}
	pci_conf_write(pa->pa_pc, pa->pa_tag, reg & ~0x3, val);
}

static void
em_read_pci_cfg(struct em_hw *hw, uint32_t reg, uint16_t *value)
{
	struct pci_attach_args *pa = &((struct em_osdep *)hw->back)->em_pa;
	pcireg_t val;

	val = pci_conf_read(pa->pa_pc, pa->pa_tag, reg & ~0x3);
	if (reg & 0x2)
		*value = (val >> 16) & 0xffff;
	else
		*value = val & 0xffff;
}

static void
em_pci_set_mwi(struct em_hw *hw)
{
	struct pci_attach_args *pa = &((struct em_osdep *)hw->back)->em_pa;

	pci_conf_write(pa->pa_pc, pa->pa_tag, PCI_COMMAND_STATUS_REG,
		(hw->pci_cmd_word | CMD_MEM_WRT_INVALIDATE));
}

static void
em_pci_clear_mwi(struct em_hw *hw)
{
	struct pci_attach_args *pa = &((struct em_osdep *)hw->back)->em_pa;

	pci_conf_write(pa->pa_pc, pa->pa_tag, PCI_COMMAND_STATUS_REG,
		(hw->pci_cmd_word & ~CMD_MEM_WRT_INVALIDATE));
}

static int32_t
em_read_pcie_cap_reg(struct em_hw *hw, uint32_t reg, uint16_t *value)
{
	return -E1000_NOT_IMPLEMENTED;
}

static void
em_disable_aspm(struct em_softc *sc)
{
	int offset;
	pcireg_t val;

	switch (sc->hw.mac_type) {
		case em_82571:
		case em_82572:
		case em_82573:
		case em_82574:
			break;
		default:
			return;
	}

	if (!pci_get_capability(sc->osdep.em_pa.pa_pc, sc->osdep.em_pa.pa_tag,
	    PCI_CAP_PCIEXPRESS, &offset, NULL))
		return;

	/* Disable PCIe Active State Power Management (ASPM). */
	val = pci_conf_read(sc->osdep.em_pa.pa_pc, sc->osdep.em_pa.pa_tag,
	    offset + PCI_PCIE_LCSR);

	switch (sc->hw.mac_type) {
		case em_82571:
		case em_82572:
			val &= ~PCI_PCIE_LCSR_ASPM_L1;
			break;
		case em_82573:
		case em_82574:
			val &= ~(PCI_PCIE_LCSR_ASPM_L0S |
			    PCI_PCIE_LCSR_ASPM_L1);
			break;
		default:
			break;
	}

	pci_conf_write(sc->osdep.em_pa.pa_pc, sc->osdep.em_pa.pa_tag,
	    offset + PCI_PCIE_LCSR, val);
}

static void
em_flush_tx_ring(struct em_queue *que)
{
	struct em_softc		*sc = que->sc;
	uint32_t		 tctl, txd_lower = E1000_TXD_CMD_IFCS;
	uint16_t		 size = 512;
	struct em_tx_desc	*txd;

	KASSERT(que->tx.sc_tx_desc_ring != NULL);

	tctl = EM_READ_REG(&sc->hw, E1000_TCTL);
	EM_WRITE_REG(&sc->hw, E1000_TCTL, tctl | E1000_TCTL_EN);

	KASSERT(EM_READ_REG(&sc->hw, E1000_TDT(que->me)) == que->tx.sc_tx_desc_head);

	txd = &que->tx.sc_tx_desc_ring[que->tx.sc_tx_desc_head];
	txd->buffer_addr = que->tx.sc_tx_dma.dma_map->dm_segs[0].ds_addr;
	txd->lower.data = htole32(txd_lower | size);
	txd->upper.data = 0;

	/* flush descriptors to memory before notifying the HW */
	bus_space_barrier(sc->osdep.mem_bus_space_tag,
	    sc->osdep.mem_bus_space_handle, 0, 0, BUS_SPACE_BARRIER_WRITE);

	if (++que->tx.sc_tx_desc_head == sc->sc_tx_slots)
		que->tx.sc_tx_desc_head = 0;

	EM_WRITE_REG(&sc->hw, E1000_TDT(que->me), que->tx.sc_tx_desc_head);
	bus_space_barrier(sc->osdep.mem_bus_space_tag, sc->osdep.mem_bus_space_handle,
	    0, 0, BUS_SPACE_BARRIER_READ|BUS_SPACE_BARRIER_WRITE);
	usec_delay(250);
}

static void
em_flush_rx_ring(struct em_queue *que)
{
	uint32_t	rctl, rxdctl;
	struct em_softc	*sc = que->sc;

	rctl = EM_READ_REG(&sc->hw, E1000_RCTL);
	EM_WRITE_REG(&sc->hw, E1000_RCTL, rctl & ~E1000_RCTL_EN);
	E1000_WRITE_FLUSH(&sc->hw);
	usec_delay(150);

	rxdctl = EM_READ_REG(&sc->hw, E1000_RXDCTL(que->me));
	/* zero the lower 14 bits (prefetch and host thresholds) */
	rxdctl &= 0xffffc000;
	/*
	 * update thresholds: prefetch threshold to 31, host threshold to 1
	 * and make sure the granularity is "descriptors" and not "cache lines"
	 */
	rxdctl |= (0x1F | (1 << 8) | E1000_RXDCTL_THRESH_UNIT_DESC);
	EM_WRITE_REG(&sc->hw, E1000_RXDCTL(que->me), rxdctl);

	/* momentarily enable the RX ring for the changes to take effect */
	EM_WRITE_REG(&sc->hw, E1000_RCTL, rctl | E1000_RCTL_EN);
	E1000_WRITE_FLUSH(&sc->hw);
	usec_delay(150);
	EM_WRITE_REG(&sc->hw, E1000_RCTL, rctl & ~E1000_RCTL_EN);
}

static void
em_flush_desc_rings(struct em_softc *sc)
{
	struct em_queue		*que = sc->queues; /* Use only first queue. */
	struct pci_attach_args	*pa = &sc->osdep.em_pa;
	uint32_t		 fextnvm11, tdlen;
	uint16_t		 hang_state;

	/* First, disable MULR fix in FEXTNVM11 */
	fextnvm11 = EM_READ_REG(&sc->hw, E1000_FEXTNVM11);
	fextnvm11 |= E1000_FEXTNVM11_DISABLE_MULR_FIX;
	EM_WRITE_REG(&sc->hw, E1000_FEXTNVM11, fextnvm11);

	/* do nothing if we're not in faulty state, or if the queue is empty */
	tdlen = EM_READ_REG(&sc->hw, E1000_TDLEN(que->me));
	hang_state = pci_conf_read(pa->pa_pc, pa->pa_tag, PCICFG_DESC_RING_STATUS);
	if (!(hang_state & FLUSH_DESC_REQUIRED) || !tdlen)
		return;
	em_flush_tx_ring(que);

	/* recheck, maybe the fault is caused by the rx ring */
	hang_state = pci_conf_read(pa->pa_pc, pa->pa_tag, PCICFG_DESC_RING_STATUS);
	if (hang_state & FLUSH_DESC_REQUIRED)
		em_flush_rx_ring(que);
}
