/* Понятия mac80211, которые знает rtw88. Подключается из shim.h. Всю работу 802.11 делает wlan.c, здесь только 2,4 ГГц, 20 МГц, b/g, станция */
#define ETH_ALEN 6
#define ETH_P_IP 0x0800
#define ETH_P_ARP 0x0806
#define ETH_P_PAE 0x888E
#define IEEE80211_NUM_TIDS 16
#define IEEE80211_NUM_ACS 4
#define IEEE80211_MAX_SSID_LEN 32
#define IEEE80211_MAX_DATA_LEN 2304
#define IEEE80211_MAX_MPDU_LEN_VHT_11454 11454
#define IEEE80211_HT_MCS_MASK_LEN 10
#define IEEE80211_TX_MAX_RATES 4
#define IEEE80211_SCTL_SEQ 0xFFF0
#define IEEE80211_MAX_CHAINS 4
enum ieee80211_ac_ { IEEE80211_AC_VO, IEEE80211_AC_VI, IEEE80211_AC_BE, IEEE80211_AC_BK };
enum nl80211_band { NL80211_BAND_2GHZ, NL80211_BAND_5GHZ, NL80211_BAND_60GHZ, NL80211_BAND_6GHZ, NUM_NL80211_BANDS };
enum nl80211_iftype { NL80211_IFTYPE_UNSPECIFIED, NL80211_IFTYPE_ADHOC, NL80211_IFTYPE_STATION, NL80211_IFTYPE_AP, NL80211_IFTYPE_AP_VLAN, NL80211_IFTYPE_WDS, NL80211_IFTYPE_MONITOR, NL80211_IFTYPE_MESH_POINT, NL80211_IFTYPE_P2P_CLIENT, NL80211_IFTYPE_P2P_GO, NL80211_IFTYPE_P2P_DEVICE, NUM_NL80211_IFTYPES };
enum nl80211_chan_width { NL80211_CHAN_WIDTH_20_NOHT, NL80211_CHAN_WIDTH_20, NL80211_CHAN_WIDTH_40, NL80211_CHAN_WIDTH_80, NL80211_CHAN_WIDTH_80P80, NL80211_CHAN_WIDTH_160, NL80211_CHAN_WIDTH_320 = 13 };
enum nl80211_dfs_regions { NL80211_DFS_UNSET, NL80211_DFS_FCC, NL80211_DFS_ETSI, NL80211_DFS_JP };
enum nl80211_reg_initiator { NL80211_REGDOM_SET_BY_CORE, NL80211_REGDOM_SET_BY_USER, NL80211_REGDOM_SET_BY_DRIVER, NL80211_REGDOM_SET_BY_COUNTRY_IE };
enum nl80211_sar_type { NL80211_SAR_TYPE_POWER, NUM_NL80211_SAR_TYPE };
enum nl80211_cqm_rssi_threshold_event { NL80211_CQM_RSSI_THRESHOLD_EVENT_LOW, NL80211_CQM_RSSI_THRESHOLD_EVENT_HIGH };
enum ieee80211_sta_rx_bandwidth { IEEE80211_STA_RX_BW_20, IEEE80211_STA_RX_BW_40, IEEE80211_STA_RX_BW_80, IEEE80211_STA_RX_BW_160, IEEE80211_STA_RX_BW_320 };
enum ieee80211_smps_mode { IEEE80211_SMPS_AUTOMATIC, IEEE80211_SMPS_OFF, IEEE80211_SMPS_STATIC, IEEE80211_SMPS_DYNAMIC };
enum rate_info_bw { RATE_INFO_BW_20, RATE_INFO_BW_5, RATE_INFO_BW_10, RATE_INFO_BW_40, RATE_INFO_BW_80, RATE_INFO_BW_160, RATE_INFO_BW_HE_RU, RATE_INFO_BW_320, RATE_INFO_BW_EHT_RU };
enum { RATE_INFO_FLAGS_MCS = 1, RATE_INFO_FLAGS_VHT_MCS = 2, RATE_INFO_FLAGS_SHORT_GI = 4, RATE_INFO_FLAGS_HE_MCS = 16, RATE_INFO_FLAGS_EHT_MCS = 128 };
enum { RX_ENC_LEGACY, RX_ENC_HT, RX_ENC_VHT, RX_ENC_HE, RX_ENC_EHT };
enum { RX_FLAG_FAILED_FCS_CRC = 1, RX_FLAG_DECRYPTED = 2, RX_FLAG_MACTIME_START = 4, RX_FLAG_NO_SIGNAL_VAL = 8, RX_FLAG_NO_PSDU = 16, RX_FLAG_AMPDU_DETAILS = 32, RX_FLAG_RADIOTAP_HE = 64, RX_FLAG_RADIOTAP_HE_MU = 128, RX_FLAG_RADIOTAP_TLV_AT_END = 256, RX_FLAG_RADIOTAP_VHT = 512 };
enum { IEEE80211_CHAN_DISABLED = 1, IEEE80211_CHAN_NO_IR = 2, IEEE80211_CHAN_RADAR = 8, IEEE80211_CHAN_NO_HT40MINUS = 32, IEEE80211_CHAN_NO_80MHZ = 128, IEEE80211_CHAN_NO_IBSS = 2, IEEE80211_CHAN_PASSIVE_SCAN = 2 };
enum { IEEE80211_TX_CTL_REQ_TX_STATUS = 1, IEEE80211_TX_CTL_NO_ACK = 4, IEEE80211_TX_CTL_AMPDU = 64, IEEE80211_TX_STAT_ACK = 512, IEEE80211_TX_CTL_SEND_AFTER_DTIM = 8, IEEE80211_TX_STAT_NOACK_TRANSMITTED = 1024, IEEE80211_TX_CTL_USE_MINRATE = 2048, IEEE80211_TX_CTL_ASSIGN_SEQ = 2, IEEE80211_TX_CTL_INJECTED = 4096, IEEE80211_TX_CTL_NO_CCK_RATE = 8192 };
enum { IEEE80211_TX_CTRL_PORT_CTRL_PROTO = 1, IEEE80211_TX_CTRL_RATE_INJECT = 8 };
enum { WLAN_CIPHER_SUITE_WEP40 = 1, WLAN_CIPHER_SUITE_TKIP = 2, WLAN_CIPHER_SUITE_CCMP = 4, WLAN_CIPHER_SUITE_WEP104 = 5, WLAN_CIPHER_SUITE_AES_CMAC, WLAN_CIPHER_SUITE_GCMP = 8, WLAN_CIPHER_SUITE_GCMP_256, WLAN_CIPHER_SUITE_CCMP_256 };
enum { IEEE80211_KEY_FLAG_PAIRWISE = 8 };
enum { IEEE80211_CONF_MONITOR = 1, IEEE80211_CONF_PS = 2, IEEE80211_CONF_IDLE = 4 };
enum { REGULATORY_STRICT_REG = 2, REGULATORY_COUNTRY_IE_IGNORE = 64, REGULATORY_WIPHY_SELF_MANAGED = 128 };
enum { IEEE80211_IFACE_ITER_NORMAL, IEEE80211_IFACE_ITER_RESUME_ALL };
/* HT/VHT: таблицы возможностей собираются, но мы их не заявляем */
#define IEEE80211_HT_CAP_LDPC_CODING 1
#define IEEE80211_HT_CAP_SUP_WIDTH_20_40 2
#define IEEE80211_HT_CAP_SGI_20 0x20
#define IEEE80211_HT_CAP_SGI_40 0x40
#define IEEE80211_HT_CAP_TX_STBC 0x80
#define IEEE80211_HT_CAP_RX_STBC 0x300
#define IEEE80211_HT_CAP_RX_STBC_SHIFT 8
#define IEEE80211_HT_CAP_MAX_AMSDU 0x800
#define IEEE80211_HT_CAP_DSSSCCK40 0x1000
#define IEEE80211_HT_MCS_TX_DEFINED 1
#define IEEE80211_HT_MAX_AMPDU_64K 3
#define IEEE80211_HT_MPDU_DENSITY_2 4
#define IEEE80211_HT_MPDU_DENSITY_16 7
#define IEEE80211_VHT_MCS_SUPPORT_0_7 0
#define IEEE80211_VHT_MCS_SUPPORT_0_8 1
#define IEEE80211_VHT_MCS_SUPPORT_0_9 2
#define IEEE80211_VHT_MCS_NOT_SUPPORTED 3
#define IEEE80211_VHT_CAP_MAX_MPDU_LENGTH_11454 2
#define IEEE80211_VHT_CAP_RXLDPC 0x10
#define IEEE80211_VHT_CAP_SHORT_GI_80 0x20
#define IEEE80211_VHT_CAP_TXSTBC 0x80
#define IEEE80211_VHT_CAP_RXSTBC_1 0x100
#define IEEE80211_VHT_CAP_RXSTBC_MASK 0x700
#define IEEE80211_VHT_CAP_SU_BEAMFORMER_CAPABLE 0x800
#define IEEE80211_VHT_CAP_SU_BEAMFORMEE_CAPABLE 0x1000
#define IEEE80211_VHT_CAP_BEAMFORMEE_STS_SHIFT 13
#define IEEE80211_VHT_CAP_SOUNDING_DIMENSIONS_SHIFT 16
#define IEEE80211_VHT_CAP_SOUNDING_DIMENSIONS_MASK (7 << 16)
#define IEEE80211_VHT_CAP_MU_BEAMFORMER_CAPABLE 0x80000
#define IEEE80211_VHT_CAP_MU_BEAMFORMEE_CAPABLE 0x100000
#define IEEE80211_VHT_CAP_HTC_VHT 0x400000
#define IEEE80211_VHT_CAP_MAX_A_MPDU_LENGTH_EXPONENT_MASK 0x3800000
struct ieee80211_mcs_info { u8 rx_mask[10]; __le16 rx_highest; u8 tx_params, reserved[3]; };
struct ieee80211_sta_ht_cap { u16 cap; bool ht_supported; u8 ampdu_factor, ampdu_density; struct ieee80211_mcs_info mcs; };
struct ieee80211_vht_mcs_info { __le16 rx_mcs_map, rx_highest, tx_mcs_map, tx_highest; };
struct ieee80211_sta_vht_cap { bool vht_supported; u32 cap; struct ieee80211_vht_mcs_info vht_mcs; };
struct ieee80211_channel { enum nl80211_band band; u32 center_freq; u16 hw_value; u32 flags; int max_power; };
struct cfg80211_bss; struct ieee80211_vif;
#include "caps.inc"
#include "ax.inc"
struct ieee80211_rate { u32 flags; u16 bitrate, hw_value, hw_value_short; };
struct ieee80211_supported_band { const void *iftype_data; int n_iftype_data; struct ieee80211_channel *channels; struct ieee80211_rate *bitrates; enum nl80211_band band; int n_channels, n_bitrates; struct ieee80211_sta_ht_cap ht_cap; struct ieee80211_sta_vht_cap vht_cap; };
struct cfg80211_chan_def { struct ieee80211_channel *chan; enum nl80211_chan_width width; u32 center_freq1, center_freq2; u16 punctured; };
struct ieee80211_chanctx_conf { struct cfg80211_chan_def def; bool radar_enabled; __aligned(16) u8 drv_priv[64]; };
struct regulatory_request { enum nl80211_reg_initiator initiator; char alpha2[3]; enum nl80211_dfs_regions dfs_region; };
struct cfg80211_sar_freq_ranges { u32 start_freq, end_freq; }; struct cfg80211_sar_capa { enum nl80211_sar_type type; u32 num_freq_ranges; const struct cfg80211_sar_freq_ranges *freq_ranges; };
struct cfg80211_sar_sub_specs { s32 power; u32 freq_range_index; }; struct cfg80211_sar_specs { enum nl80211_sar_type type; u32 num_sub_specs; struct cfg80211_sar_sub_specs sub_specs[4]; };
struct wiphy_wowlan_support { u32 flags; int n_patterns, pattern_max_len, pattern_min_len, max_nd_match_sets; }; struct cfg80211_match_set { struct { u8 ssid[32]; u8 ssid_len; } ssid; }; struct cfg80211_ssid { u8 ssid[32]; u8 ssid_len; };
struct cfg80211_sched_scan_plan { u32 interval, iterations; };
struct cfg80211_scan_request { int n_ssids, n_channels, ie_len, duration; bool duration_mandatory; struct cfg80211_ssid *ssids; const u8 *ie; u32 flags; u8 mac_addr[6], mac_addr_mask[6]; bool no_cck; struct ieee80211_channel *channels[40]; int n_6ghz_params; struct cfg80211_scan_6ghz_params { u32 short_ssid, channel_idx; u8 bssid[6]; bool unsolicited_probe, short_ssid_valid, psc_no_listen; s8 psd_20; } *scan_6ghz_params; u8 bssid[6]; };
struct ieee80211_scan_ies { const u8 *ies[NUM_NL80211_BANDS]; size_t len[NUM_NL80211_BANDS]; const u8 *common_ies; size_t common_ie_len; };
struct ieee80211_scan_request { struct ieee80211_scan_ies ies; struct cfg80211_scan_request req; };
struct wiphy { u32 flags, interface_modes, available_antennas_tx, available_antennas_rx, features; u8 perm_addr[6]; int max_scan_ssids, max_scan_ie_len; u32 regulatory_flags; struct ieee80211_supported_band *bands[NUM_NL80211_BANDS]; void (*reg_notifier)(struct wiphy *, struct regulatory_request *); const struct cfg80211_sar_capa *sar_capa; const struct wiphy_wowlan_support *wowlan; void *hw; char fw_version[32]; u32 rts_threshold; u8 *ext_features; int max_sched_scan_ssids, max_match_sets, max_sched_scan_ie_len, max_sched_scan_plans, max_sched_scan_plan_interval, max_sched_scan_plan_iterations; const void *iftype_ext_capab; int num_iftype_ext_capab; struct { u64 vif, peer; u8 max_retry; } tid_config_support; u32 max_remain_on_channel_duration; const void *regd; u16 max_ap_assoc_sta; const void *iface_combinations; int n_iface_combinations; };
struct ieee80211_conf { u32 flags; struct cfg80211_chan_def chandef; };
struct ieee80211_hw { struct ieee80211_conf conf; struct wiphy *wiphy; void *priv; int queues, extra_tx_headroom, sta_data_size, vif_data_size, txq_data_size, max_rx_aggregation_subframes, max_tx_aggregation_subframes, uapsd_queues, uapsd_max_sp_len, max_rate_tries, chanctx_data_size, radiotap_mcs_details, radiotap_vht_details; u32 hwflags; };
#define wiphy_to_ieee80211_hw(w) ((struct ieee80211_hw *)(w)->hw)
#define conf_is_ht(c) 0
struct ieee80211_tx_queue_params { u16 txop, cw_min, cw_max; u8 aifs; bool acm, uapsd, mu_edca; struct ieee80211_he_mu_edca_param_ac_rec mu_edca_param_rec; };
struct ieee80211_bss_conf { bool csa_active; const u8 *bssid; u8 *addr; u16 beacon_int; int dtim_period; bool use_short_slot, use_short_preamble, use_cts_prot, he_support, enable_beacon, mu_mimo_owner; s32 cqm_rssi_thold; u32 cqm_rssi_hyst; u32 basic_rates; struct { u8 membership[8], position[64]; } mu_group; struct { struct cfg80211_chan_def oper; } chanreq; struct ieee80211_vif *vif; bool eht_support, nontransmitted, he_ldpc; u8 bssid_index, link_id, transmitter_bssid[6]; struct { u8 color; bool enabled; } he_bss_color; struct { u32 params; } he_oper; struct ieee80211_p2p_noa_attr p2p_noa_attr; struct ieee80211_parsed_tpe tpe; enum ieee80211_ap_reg_power power_type; struct cfg80211_bss *bss; struct ieee80211_chanctx_conf *chanctx_conf; };
struct ieee80211_sta; struct ieee80211_txq;
struct ieee80211_vif { enum nl80211_iftype type; struct ieee80211_bss_conf bss_conf; struct { bool assoc, ps, idle; u16 aid; u8 ssid[32]; size_t ssid_len; u8 ap_addr[6]; __be32 arp_addr_list[4]; int arp_addr_cnt; } cfg; u8 addr[6]; u16 active_links, valid_links; struct ieee80211_bss_conf *link_conf[15]; u32 driver_flags; bool p2p; struct ieee80211_txq *txq; __aligned(16) u8 drv_priv[8192]; };
struct ieee80211_link_sta { struct ieee80211_sta *sta; u8 addr[6]; u8 link_id; struct ieee80211_sta_he_cap he_cap; struct ieee80211_sta_eht_cap eht_cap; struct { __le16 capa; } he_6ghz_capa; u32 supp_rates[NUM_NL80211_BANDS]; struct ieee80211_sta_ht_cap ht_cap; struct ieee80211_sta_vht_cap vht_cap; enum ieee80211_sta_rx_bandwidth bandwidth; u8 rx_nss; enum ieee80211_smps_mode smps_mode; struct { u16 max_amsdu_len, max_rc_amsdu_len; } agg; };
struct ieee80211_sta { u8 addr[6]; u16 aid; bool wme, tdls; bool mlo; u8 max_amsdu_subframes; u16 valid_links; struct ieee80211_link_sta *link[15]; struct ieee80211_link_sta deflink; struct ieee80211_txq *txq[IEEE80211_NUM_TIDS + 1]; __aligned(16) u8 drv_priv[8192]; };
struct ieee80211_txq { struct ieee80211_vif *vif; struct ieee80211_sta *sta; u8 tid, ac; __aligned(16) u8 drv_priv[64]; };
struct ieee80211_key_conf { u32 cipher; u8 hw_key_idx, keylen, icv_len, iv_len; s8 keyidx; u16 flags; u8 key[32]; s8 link_id; struct { long long counter; } tx_pn; };
struct ieee80211_hdr { __le16 frame_control, duration_id; u8 addr1[6], addr2[6], addr3[6]; __le16 seq_ctrl; u8 addr4[6]; } __packed;
struct ieee80211_hdr_3addr { __le16 frame_control, duration_id; u8 addr1[6], addr2[6], addr3[6]; __le16 seq_ctrl; } __packed;
struct ieee80211_mgmt { __le16 frame_control, duration; u8 da[6], sa[6], bssid[6]; __le16 seq_ctrl; union { struct { __le64 timestamp; __le16 beacon_int, capab_info; u8 variable[0]; } __packed beacon, probe_resp; struct { __le16 capab_info, listen_interval; u8 variable[0]; } __packed assoc_req; } u; } __packed;
struct ieee80211_rx_status { u64 mactime, boottime_ns; u32 device_timestamp, flag; u32 ampdu_reference; u8 he_ru, he_gi, he_dcm, link_id; bool link_valid; struct { u8 ru, gi; } eht; u16 freq; u8 enc_flags, encoding, bw, rate_idx, nss, band; s8 signal, chains, chain_signal[4]; };
struct ieee80211_tx_rate { s8 idx; u8 count; u16 flags; };
struct ieee80211_tx_info { u32 flags; u8 hw_queue, band; struct { struct { struct ieee80211_vif *vif; struct ieee80211_key_conf *hw_key; u32 flags; u8 rts_cts_rate_idx, link; struct ieee80211_tx_rate rates[4]; bool use_rts, use_cts_prot; } control; struct { struct ieee80211_tx_rate rates[4]; int ack_signal; void *status_driver_data[4]; } status; }; void *driver_data[5]; void *rate_driver_data[5]; };
struct rate_info { u8 flags, mcs, nss, bw, he_gi, he_dcm, he_ru_alloc, eht_gi, eht_ru_alloc; u16 legacy; };
struct cfg80211_scan_info; struct ieee80211_tx_control; struct sk_buff;
enum ieee80211_sta_state { IEEE80211_STA_NOTEXIST, IEEE80211_STA_NONE, IEEE80211_STA_AUTH, IEEE80211_STA_ASSOC, IEEE80211_STA_AUTHORIZED };
struct ieee80211_ops { void (*tx)(struct ieee80211_hw *, struct ieee80211_tx_control *, struct sk_buff *); int (*start)(struct ieee80211_hw *); void (*stop)(struct ieee80211_hw *, bool); int (*config)(struct ieee80211_hw *, int, u32);
    int (*add_interface)(struct ieee80211_hw *, struct ieee80211_vif *); void (*remove_interface)(struct ieee80211_hw *, struct ieee80211_vif *); void (*configure_filter)(struct ieee80211_hw *, unsigned int, unsigned int *, u64);
    void (*vif_cfg_changed)(struct ieee80211_hw *, struct ieee80211_vif *, u64); void (*link_info_changed)(struct ieee80211_hw *, struct ieee80211_vif *, struct ieee80211_bss_conf *, u64);
    int (*conf_tx)(struct ieee80211_hw *, struct ieee80211_vif *, unsigned int, u16, const struct ieee80211_tx_queue_params *); int (*sta_state)(struct ieee80211_hw *, struct ieee80211_vif *, struct ieee80211_sta *, enum ieee80211_sta_state, enum ieee80211_sta_state);
    void (*sw_scan_start)(struct ieee80211_hw *, struct ieee80211_vif *, const u8 *); void (*sw_scan_complete)(struct ieee80211_hw *, struct ieee80211_vif *);
    int (*add_chanctx)(struct ieee80211_hw *, struct ieee80211_chanctx_conf *); void (*remove_chanctx)(struct ieee80211_hw *, struct ieee80211_chanctx_conf *); void (*change_chanctx)(struct ieee80211_hw *, struct ieee80211_chanctx_conf *, u32); int (*assign_vif_chanctx)(struct ieee80211_hw *, struct ieee80211_vif *, struct ieee80211_bss_conf *, struct ieee80211_chanctx_conf *);
    const void *wake_tx_queue, *change_interface, *start_ap, *stop_ap, *set_tim, *set_key, *ampdu_action, *get_survey, *set_rts_threshold, *sta_statistics, *flush, *set_bitrate_mask, *set_antenna, *get_antenna, *reconfig_complete, *hw_scan, *cancel_hw_scan, *unassign_vif_chanctx, *switch_vif_chanctx, *channel_switch_beacon, *remain_on_channel, *cancel_remain_on_channel, *set_sar_specs, *link_sta_rc_update, *set_tid_config, *can_activate_links, *change_vif_links, *change_sta_links, *rfkill_poll, *sched_scan_start, *sched_scan_stop; };
struct station_info { u64 filled; struct rate_info txrate; };
struct ieee80211_iface_limit { int max; u16 types; }; struct ieee80211_iface_combination { const struct ieee80211_iface_limit *limits; u32 num_different_channels; u16 max_interfaces; u8 n_limits; };
#define FC_(f, m, v) ((le16_to_cpu(f) & (m)) == (v))
#define ieee80211_is_mgmt(f) FC_(f, 0x0C, 0)
#define ieee80211_is_ctl(f) FC_(f, 0x0C, 4)
#define ieee80211_is_data(f) FC_(f, 0x0C, 8)
#define ieee80211_is_data_qos(f) FC_(f, 0x8C, 0x88)
#define ieee80211_is_data_present(f) FC_(f, 0x4C, 8)
#define ieee80211_is_beacon(f) FC_(f, 0xFC, 0x80)
#define ieee80211_is_probe_resp(f) FC_(f, 0xFC, 0x50)
#define ieee80211_is_nullfunc(f) FC_(f, 0xFC, 0x48)
#define ieee80211_is_any_nullfunc(f) FC_(f, 0x4C, 0x48)
#define ieee80211_has_tods(f) FC_(f, 0x100, 0x100)
#define ieee80211_has_fromds(f) FC_(f, 0x200, 0x200)
static inline u32 ieee80211_hdrlen(u16 f) { return (f & 0x0C) == 8 ? 24 + ((f & 0x300) == 0x300 ? 6 : 0) + (f & 0x80 ? 2 : 0) : (f & 0x0C) == 4 ? 16 : 24; }
#define ether_addr_copy(d, s) memcpy(d, s, 6)
#define ether_addr_equal(a, b) (!memcmp(a, b, 6))
#define eth_zero_addr(a) memset(a, 0, 6)
#define eth_broadcast_addr(a) memset(a, 0xFF, 6)
#define is_multicast_ether_addr(a) (((const u8 *)(a))[0] & 1)
#define is_unicast_ether_addr(a) (!is_multicast_ether_addr(a))
static inline int is_zero_ether_addr(const u8 *a) { return !(a[0] | a[1] | a[2] | a[3] | a[4] | a[5]); }
static inline int is_broadcast_ether_addr(const u8 *a) { return (a[0] & a[1] & a[2] & a[3] & a[4] & a[5]) == 0xFF; }
#define is_valid_ether_addr(a) (!is_multicast_ether_addr(a) && !is_zero_ether_addr(a))
#define device_get_mac_address(d, a) (-1)
static inline void eth_random_addr(u8 *a) { u32 r = (u32)jiffies * 2654435761u; a[0] = 2; a[1] = 0xE0; a[2] = r >> 24; a[3] = r >> 16; a[4] = r >> 8; a[5] = r; }
#define ieee80211_channel_to_frequency(c, b) ((c) == 14 ? 2484 : (c) < 15 ? 2407 + 5 * (c) : 5000 + 5 * (c))
#define ieee80211_tu_to_usec(t) ((t) * 1024ul)
/* ---- буфер кадра ---- */
struct sk_buff { struct sk_buff *next, *prev; u8 *head, *data; u32 len, size; u16 queue_mapping, protocol; u8 priority; __aligned(8) u8 cb[320]; struct net_device *dev; };
struct sk_buff_head { struct sk_buff *next, *prev; u32 qlen; spinlock_t lock; };
struct sk_buff *rtw_skb(u32 n); void rtw_skb_free(struct sk_buff *s);
#define dev_alloc_skb(n) rtw_skb(n)
#define alloc_skb(n, g) rtw_skb(n)
#define __dev_alloc_skb(n, g) rtw_skb(n)
#define kfree_skb rtw_skb_free
#define dev_kfree_skb rtw_skb_free
#define dev_kfree_skb_any rtw_skb_free
#define dev_kfree_skb_irq rtw_skb_free
#define skb_reserve(s, n) ((s)->data += (n))
static inline void *skb_put(struct sk_buff *s, u32 n) { u8 *p = s->data + s->len; s->len += n; return p; }
static inline void *skb_put_zero(struct sk_buff *s, u32 n) { return memset(skb_put(s, n), 0, n); }
static inline void *skb_put_data(struct sk_buff *s, const void *d, u32 n) { return memcpy(skb_put(s, n), d, n); }
static inline void *skb_push(struct sk_buff *s, u32 n) { s->data -= n; s->len += n; return s->data; }
static inline void *skb_pull(struct sk_buff *s, u32 n) { s->data += n; s->len -= n; return s->data; }
static inline void skb_trim(struct sk_buff *s, u32 n) { if (s->len > n) s->len = n; }
#define skb_headroom(s) ((u32)((s)->data - (s)->head))
#define skb_reset_mac_header(s) do { } while (0)
#define skb_tailroom(s) ((int)((s)->size - ((s)->data - (s)->head) - (s)->len))
#define skb_tail_pointer(s) ((s)->data + (s)->len)
#define skb_get_queue_mapping(s) ((s)->queue_mapping)
#define skb_set_queue_mapping(s, q) ((s)->queue_mapping = (q))
static inline struct sk_buff *skb_copy(const struct sk_buff *s, gfp_t g) { struct sk_buff *n = rtw_skb(s->size); if (n) { skb_reserve(n, skb_headroom(s)); skb_put_data(n, s->data, s->len); memcpy(n->cb, s->cb, sizeof(n->cb)); } return n; }
#define IEEE80211_SKB_CB(s) ((struct ieee80211_tx_info *)(s)->cb)
#define IEEE80211_SKB_RXCB(s) ((struct ieee80211_rx_status *)(s)->cb)
static inline void skb_queue_head_init(struct sk_buff_head *q) { q->next = q->prev = (struct sk_buff *)q; q->qlen = 0; }
#define __skb_queue_head_init skb_queue_head_init
static inline void skb_queue_tail(struct sk_buff_head *q, struct sk_buff *s) { s->prev = q->prev; s->next = (struct sk_buff *)q; q->prev->next = s; q->prev = s; q->qlen++; }
#define __skb_queue_tail skb_queue_tail
static inline void skb_unlink(struct sk_buff *s, struct sk_buff_head *q) { s->prev->next = s->next; s->next->prev = s->prev; s->next = s->prev = 0; q->qlen--; }
#define __skb_unlink skb_unlink
#define skb_queue_len(q) ((q)->qlen)
#define skb_queue_empty(q) (!(q)->qlen)
#define skb_peek(q) ((q)->qlen ? (q)->next : (struct sk_buff *)0)
static inline struct sk_buff *skb_dequeue(struct sk_buff_head *q) { struct sk_buff *s = skb_peek(q); if (s) skb_unlink(s, q); return s; }
#define __skb_dequeue skb_dequeue
static inline void skb_queue_purge(struct sk_buff_head *q) { struct sk_buff *s; while ((s = skb_dequeue(q))) rtw_skb_free(s); }
static inline void skb_queue_splice_init(struct sk_buff_head *a, struct sk_buff_head *b) { struct sk_buff *s; while ((s = skb_dequeue(a))) skb_queue_tail(b, s); }
#define skb_queue_walk(q, s) for (s = (q)->next; s != (struct sk_buff *)(q); s = s->next)
#define skb_queue_walk_safe(q, s, n) for (s = (q)->next, n = s->next; s != (struct sk_buff *)(q); s = n, n = s->next)
/* ---- вызовы mac80211 (glue.c) ---- */
struct napi_struct { int on, enabled; int (*poll)(struct napi_struct *, int); }; struct net_device { int v; };
void ieee80211_rx_napi(struct ieee80211_hw *h, struct ieee80211_sta *s, struct sk_buff *k, struct napi_struct *n);
void ieee80211_tx_status_irqsafe(struct ieee80211_hw *h, struct sk_buff *k);
#define ieee80211_free_txskb(h, k) rtw_skb_free(k)
#define ieee80211_tx_info_clear_status(i) memset(&(i)->status, 0, sizeof((i)->status))
#define ieee80211_queue_work(h, w) rtw_work_add(w, 0)
#define ieee80211_queue_delayed_work(h, w, d) rtw_work_add(&(w)->work, d)
#define ieee80211_hw_set(h, f) do { } while (0)
#define ieee80211_stop_queue(h, q) do { } while (0)
#define ieee80211_wake_queue(h, q) do { } while (0)
#define ieee80211_stop_queues(h) do { } while (0)
#define ieee80211_wake_queues(h) do { } while (0)
#define ieee80211_restart_hw(h) rtw_restart()
#define ieee80211_connection_loss(v) do { } while (0)
#define ieee80211_request_smps(...) do { } while (0)
#define ieee80211_cqm_rssi_notify(...) do { } while (0)
#define ieee80211_scan_completed(...) do { } while (0)
#define ieee80211_start_tx_ba_session(...) 0
#define ieee80211_txq_get_depth(q, f, b) do { if (f) *(unsigned long *)(f) = 0; } while (0)
#define ieee80211_tx_dequeue(h, q) ((struct sk_buff *)0)
#define ieee80211_purge_tx_queue(h, q) skb_queue_purge(q)
#define regulatory_hint(w, a) 0
void rtw_restart(void);
extern struct ieee80211_vif rtw_vif0; extern struct ieee80211_sta rtw_sta0; extern int rtw_vif_on, rtw_sta_on;
#define ieee80211_iterate_active_interfaces_atomic(h, fl, f, d) do { if (rtw_vif_on) (f)(d, rtw_vif0.addr, &rtw_vif0); } while (0)
#define ieee80211_iterate_active_interfaces(h, fl, f, d) ieee80211_iterate_active_interfaces_atomic(h, fl, f, d)
#define ieee80211_iterate_stations_atomic(h, f, d) do { if (rtw_sta_on) (f)(d, &rtw_sta0); } while (0)
#define ieee80211_iter_keys(...) do { } while (0)
#define ieee80211_iter_keys_atomic(...) do { } while (0)
#define ieee80211_find_sta(v, a) (rtw_sta_on && !memcmp(rtw_sta0.addr, a, 6) ? &rtw_sta0 : (struct ieee80211_sta *)0)
#define ieee80211_find_sta_by_ifaddr(h, a, b) ieee80211_find_sta(0, a)

enum led_brightness { LED_OFF, LED_ON }; struct led_classdev { int v; };
#define ieee80211_ac_numbers ieee80211_ac_
struct ieee80211_tx_control { struct ieee80211_sta *sta; };
struct ieee80211_mutable_offsets { u16 tim_offset, tim_length, cntdwn_counter_offs[2]; };
struct cfg80211_scan_info { bool aborted; };
struct cfg80211_bitrate_mask { struct { u32 legacy; u8 ht_mcs[10]; u16 vht_mcs[8], he_mcs[8], eht_mcs[16]; u8 gi, he_gi, he_ltf, eht_gi, eht_ltf; } control[NUM_NL80211_BANDS]; };
struct udphdr { __be16 source, dest, len, check; }; struct iphdr { u8 protocol; };
#define IPPROTO_UDP 17
#define ip_hdr(s) ({ static struct iphdr i_; &i_; })
#define udp_hdr(s) ({ static struct udphdr i_; &i_; })
#define FCS_LEN 4
enum { WIPHY_FLAG_SUPPORTS_TDLS = 1, WIPHY_FLAG_TDLS_EXTERNAL_SETUP = 2, WIPHY_FLAG_HAS_CHANNEL_SWITCH = 4, NL80211_FEATURE_SCAN_RANDOM_MAC_ADDR = 1, NL80211_EXT_FEATURE_CAN_REPLACE_PTK0 = 1, NL80211_EXT_FEATURE_SCAN_RANDOM_SN, NL80211_EXT_FEATURE_SET_SCAN_DWELL, NL80211_SCAN_FLAG_RANDOM_ADDR = 1, NL80211_SCAN_FLAG_RANDOM_SN = 2 };
#define wiphy_ext_feature_set(w, f) do { } while (0)
#define ieee80211_register_hw(h) 0
#define ieee80211_unregister_hw(h) do { } while (0)
#define ieee80211_free_hw(h) do { } while (0)
struct ieee80211_hw *ieee80211_alloc_hw(size_t n, const struct ieee80211_ops *o);
#define SET_IEEE80211_PERM_ADDR(h, a) memcpy((h)->wiphy->perm_addr, a, 6)
#define SET_IEEE80211_DEV(h, d) do { } while (0)
struct sk_buff *rtw_template(int fc, struct ieee80211_vif *v);          /* кадры, которые карта шлёт сама */
#define ieee80211_nullfunc_get(h, v, l, q) rtw_template(0x48 | ((q) ? 0x80 : 0) | 0x100, v)
#define ieee80211_pspoll_get(h, v) rtw_template(0xA4, v)
#define ieee80211_probereq_get(h, a, s, n, t) rtw_template(0x40, &rtw_vif0)
#define ieee80211_proberesp_get(h, v) rtw_template(0x50, v)
#define ieee80211_beacon_get_tim(h, v, a, b, l) rtw_template(0x80, v)
#define ieee80211_beacon_get_template(h, v, o, l) rtw_template(0x80, v)
#define ieee80211_beacon_update_cntdwn(v, l) 0
#define ieee80211_beacon_cntdwn_is_complete(v, l) 0
#define ieee80211_csa_finish(v, l) do { } while (0)
#define get_random_mask_addr(d, a, m) memcpy(d, a, 6)
#define cfg80211_get_ies_channel_number(...) (-1)
#define cfg80211_ssid_eq(a, b) 0
u32 cfg80211_calculate_bitrate(struct rate_info *r);
#define alloc_netdev_dummy(n) ({ static struct net_device d_; &d_; })
#define free_netdev(d) do { } while (0)
#define netif_napi_add(d, n, f) ((n)->poll = (f))
#define netif_napi_del(n) do { } while (0)
#define napi_enable(n) ((n)->enabled = 1)
#define napi_disable(n) ((n)->enabled = 0)
#define napi_synchronize(n) do { } while (0)
#define napi_schedule(n) ((n)->on = 1)
#define napi_complete_done(n, w) ((n)->on = 0, 1)
#define for_each_active_interface(v, h) for ((v) = rtw_vif_on ? &rtw_vif0 : 0; (v); (v) = 0)
