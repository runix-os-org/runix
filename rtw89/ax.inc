/* Понятия 802.11ax/be, которые знает rtw89 (дополнение к mac.inc). Часть нужна только, чтобы собралось: мы станция b/g на 20 МГц */
#define IEEE80211_MLD_MAX_NUM_LINKS 15
#define IEEE80211_MAX_TX_RETRY 31
#define IEEE80211_SN_MASK 0xFFF
#define IEEE80211_STYPE_ACTION 0xD0
#define IEEE80211_STYPE_DATA 0
#define IEEE80211_STYPE_QOS_DATA 0x80
#define IEEE80211_FTYPE_DATA 8
#define IEEE80211_FTYPE_MGMT 0
#define IEEE80211_FCTL_TODS 0x100
#define IEEE80211_FCTL_PM 0x1000
#define IEEE80211_FCTL_PROTECTED 0x4000
#define IEEE80211_FCTL_ORDER 0x8000
#define IEEE80211_QOS_CTL_LEN 2
#define IEEE80211_QOS_CTL_TAG1D_MASK 7
#define IEEE80211_QOS_CTL_EOSP 16
#define NL80211_CHAN_NO_HT 0
#define NL80211_SCAN_FLAG_COLOCATED_6GHZ 0x4000
enum nl80211_he_ru_alloc { NL80211_RATE_INFO_HE_RU_ALLOC_26, NL80211_RATE_INFO_HE_RU_ALLOC_52, NL80211_RATE_INFO_HE_RU_ALLOC_106, NL80211_RATE_INFO_HE_RU_ALLOC_242, NL80211_RATE_INFO_HE_RU_ALLOC_484, NL80211_RATE_INFO_HE_RU_ALLOC_996, NL80211_RATE_INFO_HE_RU_ALLOC_2x996 };
enum nl80211_he_gi { NL80211_RATE_INFO_HE_GI_0_8, NL80211_RATE_INFO_HE_GI_1_6, NL80211_RATE_INFO_HE_GI_3_2 };
enum nl80211_eht_gi { NL80211_RATE_INFO_EHT_GI_0_8, NL80211_RATE_INFO_EHT_GI_1_6, NL80211_RATE_INFO_EHT_GI_3_2 };
enum { NL80211_TID_CONFIG_ATTR_AMPDU_CTRL, NL80211_TID_CONFIG_ATTR_AMSDU_CTRL, NL80211_TID_CONFIG_ENABLE };
enum ieee80211_ap_reg_power { IEEE80211_REG_UNSET_AP, IEEE80211_REG_LPI_AP, IEEE80211_REG_SP_AP, IEEE80211_REG_VLP_AP };
enum ieee80211_roc_type { IEEE80211_ROC_TYPE_NORMAL, IEEE80211_ROC_TYPE_MGMT_TX };
enum { WLAN_EID_SUPP_RATES = 1, WLAN_EID_VENDOR_SPECIFIC = 221, WLAN_EID_EXTENSION = 255, WLAN_EID_EXT_HE_OPERATION = 36, WLAN_EID_EXT_CAPABILITY = 127, WLAN_CATEGORY_SA_QUERY = 8, WLAN_ACTION_SA_QUERY_RESPONSE = 1, WLAN_OUI_WFA = 0x506f9a, WLAN_OUI_TYPE_WFA_P2P = 9 };
struct ieee80211_p2p_noa_desc { u8 count; __le32 duration, interval, start_time; } __packed; struct ieee80211_p2p_noa_attr { u8 index, oppps_ctwindow; struct ieee80211_p2p_noa_desc desc[4]; } __packed;
struct ieee80211_he_cap_elem { u8 mac_cap_info[6], phy_cap_info[11]; }; struct ieee80211_he_mcs_nss_supp { __le16 rx_mcs_80, tx_mcs_80, rx_mcs_160, tx_mcs_160, rx_mcs_80p80, tx_mcs_80p80; };
struct ieee80211_sta_he_cap { bool has_he; struct ieee80211_he_cap_elem he_cap_elem; struct ieee80211_he_mcs_nss_supp he_mcs_nss_supp; u8 ppe_thres[25]; };
struct ieee80211_eht_cap_elem_fixed { u8 mac_cap_info[2], phy_cap_info[9]; }; struct ieee80211_eht_mcs_nss_supp_20mhz_only { union { struct { u8 rx_tx_mcs7_max_nss, rx_tx_mcs9_max_nss, rx_tx_mcs11_max_nss, rx_tx_mcs13_max_nss; }; u8 rx_tx_max_nss[4]; }; };
struct ieee80211_eht_mcs_nss_supp_bw { union { struct { u8 rx_tx_mcs9_max_nss, rx_tx_mcs11_max_nss, rx_tx_mcs13_max_nss; }; u8 rx_tx_max_nss[3]; }; };
struct ieee80211_eht_mcs_nss_supp { union { struct ieee80211_eht_mcs_nss_supp_20mhz_only only_20mhz; struct { struct ieee80211_eht_mcs_nss_supp_bw _80, _160, _320; } bw; }; };
struct ieee80211_sta_eht_cap { bool has_eht; struct ieee80211_eht_cap_elem_fixed eht_cap_elem; struct ieee80211_eht_mcs_nss_supp eht_mcs_nss_supp; u8 eht_ppe_thres[32]; };
struct ieee80211_sband_iftype_data { u16 types_mask; struct ieee80211_sta_he_cap he_cap; struct { __le16 capa; } he_6ghz_capa; struct ieee80211_sta_eht_cap eht_cap; };
struct ieee80211_he_mu_edca_param_ac_rec { u8 aifsn, ecw_min_max, mu_edca_timer; } __packed;
struct ieee80211_parsed_tpe_eirp { bool valid; s8 power[5]; u8 count; }; struct ieee80211_parsed_tpe_psd { bool valid; s8 power[16]; u8 count, n; };
struct ieee80211_parsed_tpe { struct ieee80211_parsed_tpe_eirp max_local[2], max_reg_client[2]; struct ieee80211_parsed_tpe_psd psd_local[2], psd_reg_client[2]; };
struct ieee80211_radiotap_he { __le16 data1, data2, data3, data4, data5, data6; }; struct ieee80211_radiotap_he_mu { __le16 flags1, flags2; u8 ru_ch1[4], ru_ch2[4]; };
struct ieee80211_radiotap_vht { __le16 known; u8 flags, bandwidth, mcs_nss[4], coding, group_id; __le16 partial_aid; }; struct ieee80211_radiotap_tlv { __le16 type, len; u8 data[0]; };
struct ieee80211_radiotap_eht { __le32 known, data[9]; __le32 user_info[0]; }; struct ieee80211_radiotap_eht_usig { __le32 common, value, mask; };
struct ieee80211_trigger { __le16 frame_control, duration; u8 ra[6], ta[6]; __le64 common_info; u8 variable[0]; } __packed;
struct wiphy_iftype_ext_capab { enum nl80211_iftype iftype; const u8 *extended_capabilities, *extended_capabilities_mask; u8 extended_capabilities_len; u16 eml_capabilities, mld_capa_and_ops; };
struct ieee80211_mmie { u8 element_id, length; __le16 key_id; u8 sequence_number[6], mic[8]; } __packed; struct ieee80211_sta; struct ieee80211_ampdu_params { int action; struct ieee80211_sta *sta; u16 tid, ssn, buf_size, timeout; bool amsdu; };
struct element { u8 id, datalen; u8 data[0]; } __packed; struct cfg80211_bss_ies { int len; u8 data[0]; }; struct cfg80211_bss { const struct cfg80211_bss_ies *ies; u8 bssid[6]; };
struct ieee80211_he_6ghz_oper { u8 primary, control, ccfs0, ccfs1, minrate; }; struct ieee80211_he_operation { __le32 he_oper_params; __le16 he_mcs_nss_set; u8 optional[0]; } __packed;
struct ieee80211_regdomain { char alpha2[3]; }; struct cfg80211_match_set; struct ieee80211_channel; struct cfg80211_sched_scan_plan; struct cfg80211_ssid; struct cfg80211_sched_scan_request { u32 n_ssids; struct cfg80211_ssid *ssids; int n_match_sets, n_channels, n_scan_plans; struct cfg80211_match_set *match_sets; struct ieee80211_channel **channels; struct cfg80211_sched_scan_plan *scan_plans; const u8 *ie; size_t ie_len; u32 flags, delay; u8 mac_addr[6], mac_addr_mask[6]; }; struct cfg80211_wowlan { int v; }; struct cfg80211_tid_cfg { u8 tids; u64 mask; u8 ampdu, amsdu; }; struct cfg80211_tid_config { u32 n_tid_conf; struct cfg80211_tid_cfg tid_conf[1]; };
struct rcu_head { int v; }; typedef struct { int refs; } refcount_t; typedef long long ktime_t; struct mc_subled { int v; }; struct led_classdev_mc { int v; };
/* работа под замком wiphy: у нас один поток */
struct wiphy_work { struct work_struct w; void (*fn)(struct wiphy *, struct wiphy_work *); }; struct wiphy_delayed_work { struct wiphy_work work; };
void rtw_wiphy_run(struct work_struct *w);              /* glue.c */
#define wiphy_work_init(x, f) do { (x)->fn = (f); INIT_WORK(&(x)->w, rtw_wiphy_run); } while (0)
#define wiphy_delayed_work_init(x, f) wiphy_work_init(&(x)->work, f)
#define wiphy_work_queue(h, x) rtw_work_add(&(x)->w, 0)
#define wiphy_work_cancel(h, x) rtw_work_del(&(x)->w)
#define wiphy_work_flush(h, x) do { } while (0)
#define wiphy_delayed_work_queue(h, x, d) rtw_work_add(&(x)->work.w, d)
#define wiphy_delayed_work_cancel(h, x) rtw_work_del(&(x)->work.w)
#define wiphy_delayed_work_flush(h, x) do { } while (0)
#define wiphy_lock(h) do { } while (0)
#define wiphy_unlock(h) do { } while (0)
#define wiphy_rfkill_set_hw_state(h, b) do { } while (0)
#define wiphy_rfkill_start_polling(h) do { } while (0)
#define wiphy_rfkill_stop_polling(h) do { } while (0)
#define wiphy_dereference(h, x) (x)
#define rcu_dereference_wiphy(h, x) (x)
#define rcu_dereference_check(x, c) (x)
#define rcu_dereference_protected(x, c) (x)
#define rcu_access_pointer(x) (x)
#define kfree_rcu(p, m) rtw_free(p)
#define rtnl_lock() do { } while (0)
#define rtnl_unlock() do { } while (0)
#define UINT_MAX 0xFFFFFFFFu
#define ESRCH 3
#define EFAULT 14
#define ENOLINK 67
#define EPROTO 71
#define ERANGE 34
#define ECANCELED 125
#define EEXIST 17
#define EINPROGRESS 115
#define guard(x) guard_nop_
#define guard_nop_() do { } while (0)
#define scoped_guard(...) if (1)
#define DECLARE_FLEX_ARRAY(t, n) t n[0]
#define __counted_by_le(x)
#define __counted_by_be(x)
#define U16_MAX 65535
#define U32_MAX 0xFFFFFFFFu
#define U64_MAX (~0ull)
#define S16_MAX 32767
#define S16_MIN (-32768)
typedef unsigned long kernel_ulong_t;
enum { PCI_VENDOR_ID_REALTEK = 0x10EC, PCI_VENDOR_ID_ASMEDIA = 0x1B21, PCI_VENDOR_ID_SPACEMIT = 0x201F, PCI_DEVICE_ID_SPACEMIT_K3 = 1, PCI_EXT_CAP_ID_L1SS = 0x1E, PCI_L1SS_CTL1 = 8, PCI_L1SS_CTL1_L1SS_MASK = 15, PCI_EXP_DEVCTL2_LTR_EN = 0x400 };
enum { IPPROTO_ICMP = 1, IPPROTO_TCP = 6, ARPOP_REPLY = 2, ARPHRD_ETHER = 1, NET_SKB_PAD = 64, NAPI_POLL_WEIGHT = 64 };
struct arphdr { __be16 ar_hrd, ar_pro; u8 ar_hln, ar_pln; __be16 ar_op; }; struct pci_driver { const char *name; const void *id_table, *probe, *remove, *shutdown, *err_handler; struct { const void *pm; } driver; };
#define PCI_DEVICE(v, d) .vendor = (v), .device = (d)
static const u8 rfc1042_header[6] = { 0xAA, 0xAA, 3, 0, 0, 0 };
enum ieee80211_key_len { WLAN_KEY_LEN_WEP40 = 5, WLAN_KEY_LEN_WEP104 = 13, WLAN_KEY_LEN_CCMP = 16, WLAN_KEY_LEN_CCMP_256 = 32, WLAN_KEY_LEN_TKIP = 32, WLAN_KEY_LEN_AES_CMAC = 16 };
enum mac80211_rate_control_flags { IEEE80211_TX_RC_USE_RTS_CTS = 1, IEEE80211_TX_RC_MCS = 8, IEEE80211_TX_RC_40_MHZ_WIDTH = 32, IEEE80211_TX_RC_SHORT_GI = 128, IEEE80211_TX_RC_VHT_MCS = 256, IEEE80211_TX_RC_80_MHZ_WIDTH = 512, IEEE80211_TX_RC_160_MHZ_WIDTH = 1024 };
#define SUPPORTS_VHT_EXT_NSS_BW 0
#define ieee80211_hw_check(h, f) 0
#define ieee80211_emulate_add_chanctx 0
#define ieee80211_emulate_remove_chanctx 0
#define ieee80211_emulate_change_chanctx 0
#define ieee80211_emulate_switch_vif_chanctx 0
#define struct_size_t(t, m, n) (sizeof(t) + sizeof(((t *)0)->m[0]) * (n))
#define flex_array_size(p, m, n) (sizeof((p)->m[0]) * (n))
#define for_each_station(s, h) for ((s) = rtw_sta_on ? &rtw_sta0 : 0; (s); (s) = 0)
#define BITS_TO_BYTES(n) DIV_ROUND_UP(n, 8)
#define BITS_PER_TYPE(t) ((int)sizeof(t) * 8)
#define container_of_const container_of
#define __acquires(x)
#define __releases(x)
#define __same_type(a, b) 1
/* ---- мелочи Linux, которых не было у rtw88 ---- */
#define typecheck(t, x) 1
#define devm_kzalloc_flex(d, p, m, n) rtw_alloc(sizeof(p) + sizeof((p).m[0]) * (n))
#define kzalloc_flex(p, m, n, ...) rtw_alloc(sizeof(p) + sizeof((p).m[0]) * (n))
#define devm_kzalloc_objs(d, p, n, ...) rtw_alloc(sizeof(p) * (n))
#define devm_kzalloc_obj(d, p, ...) rtw_alloc(sizeof(p))
#define vzalloc(n) rtw_alloc(n)
#define list_for_each_safe(p, n, h) for (p = (h)->next, n = p->next; p != (h); p = n, n = p->next)
#define ALIGN_DOWN(x, a) round_down(x, a)
#define DIV_ROUND_DOWN_ULL(a, b) div_u64(a, b)
#define roundup_u64(a, b) (rtw_div64((a) + (b) - 1, b, 0) * (b))
#define ERR_PTR(e) ((void *)(long)(e))
#define PTR_ERR(p) ((long)(p))
#define IS_ERR(p) ((unsigned long)(p) >= (unsigned long)-4095)
#define field_get(m, r) FIELD_GET(m, r)
#define FIELD_GET_SIGNED(m, r) ({ int w_ = __builtin_popcountll(m); (s32)((u32)FIELD_GET(m, r) << (32 - w_)) >> (32 - w_); })
#define __test_and_set_bit test_and_set_bit
#define assign_bit(n, p, v) do { if (v) set_bit(n, p); else clear_bit(n, p); } while (0)
#define __assign_bit assign_bit
#define bitmap_copy(d, s, n) memcpy(d, s, BITS_TO_LONGS(n) * sizeof(long))
#define bitmap_or(d, a, b, n) do { for (int i_ = 0; i_ < BITS_TO_LONGS(n); i_++) (d)[i_] = (a)[i_] | (b)[i_]; } while (0)
static inline int bitmap_weight(const unsigned long *p, int n) { int k = 0; for (int i = 0; i < n; i++) k += test_bit(i, p); return k; }
static inline void bitmap_fill(unsigned long *p, int n) { for (int i = 0; i < n; i++) set_bit(i, p); }
#define atomic64_read(a) ((a)->counter)
#define atomic64_inc_return(a) (++(a)->counter)
static inline int atomic_cmpxchg(atomic_t *a, int o, int n) { int r = a->v; if (r == o) a->v = n; return r; }
#define refcount_read(r) ((r)->refs)
#define refcount_set(r, n) ((r)->refs = (n))
#define refcount_inc_not_zero(r) ((r)->refs ? ++(r)->refs : 0)
#define refcount_dec_and_test(r) (--(r)->refs == 0)
#define completion_done(c) ((c)->done)
#define jiffies_to_msecs(j) ((u32)(j) * 10)
#define ktime_get() ((ktime_t)jiffies * 10000000ll)
#define ktime_get_ns() ktime_get()
#define ktime_ms_delta(a, b) ((s64)rtw_div64((a) - (b), 1000000, 0))
#define ktime_us_delta(a, b) ((s64)rtw_div64((a) - (b), 1000, 0))
#define ktime_get_boottime() ktime_get()
#define local_bh_disable() do { } while (0)
#define local_bh_enable() do { } while (0)
#define spin_lock_irq(x) do { } while (0)
#define spin_unlock_irq(x) do { } while (0)
#define mod_delayed_work(q, w, d) ({ rtw_work_del(&(w)->work); rtw_work_add(&(w)->work, d); })
#define dev_info_once(d, f, ...) rtw_log(f, ##__VA_ARGS__)
#define dmi_first_match(t) ((const struct dmi_system_id *)0)
#define str_yes_no(x) ((x) ? "yes" : "no")
#define str_on_off(x) ((x) ? "on" : "off")
#define str_enable_disable(x) ((x) ? "enable" : "disable")
#define umin(a, b) min_t(u32, a, b)
#define ilog2(x) (31 - __builtin_clz(x))
#define upper_32_bits(x) ((u32)((u64)(x) >> 32))
#define lower_32_bits(x) ((u32)(x))
#define le16_add_cpu(p, v) (*(p) += (v))
#define get_random_u32() ((u32)jiffies * 2654435761u >> 3)
static inline u32 get_unaligned_le32(const void *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline u16 get_unaligned_le16(const void *p) { u16 v; memcpy(&v, p, 2); return v; }
static inline void put_unaligned_le32(u32 v, void *p) { memcpy(p, &v, 4); }
static inline void sort(void *b, size_t n, size_t z, int (*cmp)(const void *, const void *), void *x) { u8 *a = b, t[64]; for (size_t i = 1; i < n; i++) for (size_t j = i; j && cmp(a + (j - 1) * z, a + j * z) > 0; j--) { memcpy(t, a + j * z, z); memcpy(a + j * z, a + (j - 1) * z, z); memcpy(a + (j - 1) * z, t, z); } }
int rtw_cfg_read(int r, int n); void rtw_cfg_write(int r, u32 v, int n);      /* glue.c: настройки PCI карты */
#define pci_read_config_byte(p, r, v) ({ *(v) = (u8)rtw_cfg_read(r, 1); 0; })
#define pci_read_config_dword(p, r, v) ({ *(v) = (u32)rtw_cfg_read(r, 4); 0; })
#define pci_write_config_byte(p, r, v) ({ rtw_cfg_write(r, v, 1); 0; })
#define pci_find_ext_capability(p, c) 0
#define pci_d3cold_disable(p) do { } while (0)
#define pcie_capability_clear_word(p, r, v) do { } while (0)
#define pcie_capability_read_dword(p, r, v) ({ *(v) = 0; 0; })
/* ---- mac80211: очередей и нескольких связей (MLO) у нас нет ---- */
#define cfg80211_6ghz_power_type(...) IEEE80211_REG_LPI_AP
#define cfg80211_bss_iter(...) do { } while (0)
#define cfg80211_find_elem(e, d, n) ((const struct element *)0)
#define cfg80211_find_ext_elem(e, d, n) ((const struct element *)0)
#define cfg80211_chandef_create(d, c, t) do { memset(d, 0, sizeof(*(d))); (d)->chan = (c); (d)->width = NL80211_CHAN_WIDTH_20_NOHT; (d)->center_freq1 = (c)->center_freq; } while (0)
#define get_wiphy_regdom(w) ((const struct ieee80211_regdomain *)0)
#define _ieee80211_set_sband_iftype_data(b, d, n) do { (b)->iftype_data = (d); (b)->n_iftype_data = (n); } while (0)
#define ieee80211_he_6ghz_oper(o) ((const struct ieee80211_he_6ghz_oper *)0)
#define ieee80211_he_oper_size(p) 0
#define ieee80211_get_tid(h) (*(const u16 *)((const u8 *)(h) + 24) & 15)
#define ieee80211_get_sn(h) ((h)->seq_ctrl >> 4)
#define ieee80211_sn_less(a, b) ((((a) - (b)) & 0xFFF) > 0x800)
#define ieee80211_has_a4(f) FC_(f, 0x300, 0x300)
#define ieee80211_has_pm(f) FC_(f, 0x1000, 0x1000)
#define ieee80211_is_pspoll(f) FC_(f, 0xFC, 0xA4)
#define ieee80211_is_trigger(f) FC_(f, 0xFC, 0x24)
#define ieee80211_is_assoc_req(f) FC_(f, 0xFC, 0)
#define ieee80211_is_qos_nullfunc(f) FC_(f, 0xFC, 0xC8)
#define ieee80211_vif_is_mld(v) 0
#define ieee80211_vif_usable_links(v) 0
#define ieee80211_set_active_links(v, l) 0
#define ieee80211_beacon_loss(v) do { } while (0)
#define ieee80211_next_txq(h, a) ((struct ieee80211_txq *)0)
#define ieee80211_return_txq(h, q, f) do { } while (0)
#define ieee80211_txq_schedule_start(h, a) do { } while (0)
#define ieee80211_txq_schedule_end(h, a) do { } while (0)
#define ieee80211_tx_dequeue_ni(h, q) ((struct sk_buff *)0)
#define ieee80211_tx_status_ni(h, k) ieee80211_tx_status_irqsafe(h, k)
#define ieee80211_stop_tx_ba_session(s, t) 0
#define ieee80211_ready_on_channel(h) do { } while (0)
#define ieee80211_remain_on_channel_expired(h) do { } while (0)
#define ieee80211_sta_ps_transition(s, x) 0
#define ieee80211_sta_pspoll(s) do { } while (0)
#define ieee80211_sta_uapsd_trigger(s, t) do { } while (0)
#define ieee80211_sta_recalc_aggregates(s) do { } while (0)
#define napi_is_scheduled(n) ((n)->on)
/* ---- mac80211.c драйвера ---- */
enum { FIF_ALLMULTI = 2, FIF_FCSFAIL = 4, FIF_BCN_PRBRESP_PROMISC = 16, FIF_OTHER_BSS = 64, FIF_PROBE_REQ = 256 };
enum { IEEE80211_CONF_CHANGE_MONITOR = 8, IEEE80211_CONF_CHANGE_PS = 16, IEEE80211_CONF_CHANGE_CHANNEL = 64, IEEE80211_CONF_CHANGE_IDLE = 256 };
enum { BSS_CHANGED_ASSOC = 1, BSS_CHANGED_ERP_SLOT = 8, BSS_CHANGED_BSSID = 128, BSS_CHANGED_BEACON = 256, BSS_CHANGED_CQM = 1 << 11, BSS_CHANGED_ARP_FILTER = 1 << 13, BSS_CHANGED_PS = 1 << 17, BSS_CHANGED_P2P_PS = 1 << 19, BSS_CHANGED_MU_GROUPS = 1 << 23, BSS_CHANGED_HE_BSS_COLOR = 1 << 28, BSS_CHANGED_TPE = 1 << 29, BSS_CHANGED_MLD_VALID_LINKS = 1 << 30 };
enum { IEEE80211_VIF_BEACON_FILTER = 1, IEEE80211_VIF_SUPPORTS_CQM_RSSI = 2, IEEE80211_TX_CTL_TX_OFFCHAN = 1 << 20, SURVEY_INFO_NOISE_DBM = 1, NL80211_STA_INFO_TX_BITRATE = 8 };
enum ieee80211_ampdu_mlme_action { IEEE80211_AMPDU_RX_START, IEEE80211_AMPDU_RX_STOP, IEEE80211_AMPDU_TX_START, IEEE80211_AMPDU_TX_STOP_CONT, IEEE80211_AMPDU_TX_STOP_FLUSH, IEEE80211_AMPDU_TX_STOP_FLUSH_CONT, IEEE80211_AMPDU_TX_OPERATIONAL, IEEE80211_AMPDU_TX_START_IMMEDIATE };
enum set_key_cmd { SET_KEY, DISABLE_KEY }; enum ieee80211_reconfig_type { IEEE80211_RECONFIG_TYPE_RESTART, IEEE80211_RECONFIG_TYPE_SUSPEND }; enum ieee80211_chanctx_switch_mode { CHANCTX_SWMODE_REASSIGN_VIF, CHANCTX_SWMODE_SWAP_CONTEXTS };
struct survey_info { struct ieee80211_channel *channel; u64 time; u32 filled; s8 noise; }; struct ieee80211_vif_chanctx_switch { struct ieee80211_vif *vif; struct ieee80211_bss_conf *link_conf; struct ieee80211_chanctx_conf *old_ctx, *new_ctx; };
#define kcalloc(n, z, g) rtw_alloc((n) * (z))
#define kzalloc_objs(p, n, ...) rtw_alloc(sizeof(p) * (n))
#define devm_kfree(d, p) rtw_free(p)
#define list_move_tail(e, h) do { list_del(e); list_add_tail(e, h); } while (0)
static inline void list_splice_tail(struct list_head *l, struct list_head *h) { if (!list_empty(l)) { l->next->prev = h->prev; h->prev->next = l->next; l->prev->next = h; h->prev = l->prev; } }
static inline void *memchr_inv(const void *p, int c, size_t n) { const u8 *b = p; for (; n; n--, b++) if (*b != (u8)c) return (void *)b; return 0; }
int rtw_request_fw(const struct firmware **f, const char *name);
#define request_firmware(f, n, d) rtw_request_fw(f, n)
#define firmware_request_nowarn(f, n, d) rtw_request_fw(f, n)
#define cfg80211_channel_is_psc(c) 0
#define skb_queue_splice(a, b) skb_queue_splice_init(a, b)
#define pskb_expand_head(s, a, b, g) (-ENOMEM)
size_t strlen(const char *);
