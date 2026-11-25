/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * SM8250 legacy ICE firmware ABI, based on Qualcomm's 4.19 crypto-qti-tz.
 * Kept local to the pipa bring-up; never pass wrapped bytes through UFS cfg.
 */
#ifndef _UFS_PIPA_CRYPTO_H
#define _UFS_PIPA_CRYPTO_H

#include <linux/crc32.h>
#include <linux/of.h>
#if IS_ENABLED(CONFIG_QTEE_SHM_BRIDGE) && IS_ENABLED(CONFIG_QCOM_SCM)
#include <linux/qtee_shmbridge.h>
#include <soc/qcom/qseecom_scm.h>

static bool pipa_wrapped_crypto_enabled(void)
{
	return of_machine_is_compatible("xiaomi,pipa") &&
	       qtee_shmbridge_is_enabled();
}

static int pipa_ice_program_wrapped(struct ufs_hba *hba,
				   const struct blk_crypto_key *key,
				   unsigned int slot)
{
	struct qtee_shm shm = {};
	struct qseecom_scm_desc desc = {};
	int err;
	unsigned int dus = key->crypto_cfg.data_unit_size / 512;
	u32 fingerprint = crc32_le(~0U, key->raw, key->size);
	u64 secure_ret;

	if (key->crypto_cfg.crypto_mode != BLK_ENCRYPTION_MODE_AES_256_XTS ||
	    !dus || dus > 128 || key->size <= BLK_CRYPTO_SW_SECRET_SIZE)
		return -EINVAL;

	err = qtee_shmbridge_allocate_shm(key->size, &shm);
	if (err)
		return err;
	memcpy(shm.vaddr, key->raw, key->size);
	qtee_shmbridge_flush_shm_buf(&shm);
	desc.arginfo = SCM_ARGS(6, SCM_VAL, SCM_RW, SCM_VAL,
			       SCM_VAL, SCM_VAL, SCM_VAL);
	desc.args[0] = slot;
	desc.args[1] = shm.paddr;
	desc.args[2] = key->size;
	desc.args[3] = 3; /* ICE_CIPHER_MODE_XTS_256 */
	desc.args[4] = dus;
	desc.args[5] = 10; /* UFS_CE, not SDCC_CE */
	ufshcd_hold(hba);
	err = qcom_scm_qseecom_call(SCM_SIP_FNID(SCM_SVC_ES, 5), &desc, false);
	ufshcd_release(hba);
	secure_ret = desc.ret[0];
	if (err)
		dev_err_ratelimited(hba->dev,
			"pipa-ice: wrapped program slot=%u size=%u dus=%u fp=%08x transport=%d secure=%lld\n",
			slot, key->size, dus, fingerprint, err, secure_ret);
	else
		dev_info(hba->dev, "pipa-ice: wrapped program slot=%u size=%u dus=%u fp=%08x transport=0 secure=%lld\n",
			 slot, key->size, dus, fingerprint, secure_ret);
	memzero_explicit(shm.vaddr, shm.size);
	qtee_shmbridge_flush_shm_buf(&shm);
	qtee_shmbridge_free_shm(&shm);
	return err;
}

static int pipa_ice_evict_wrapped(struct ufs_hba *hba, unsigned int slot)
{
	struct qseecom_scm_desc desc = {
		.arginfo = SCM_ARGS(2),
		.args = { slot, 10 },
	};
	int err;

	ufshcd_hold(hba);
	err = qcom_scm_qseecom_call(SCM_SIP_FNID(SCM_SVC_ES, 6), &desc, false);
	ufshcd_release(hba);
	return err;
}

static int pipa_ice_derive_secret(struct blk_crypto_profile *profile,
				const u8 *key, size_t size,
				u8 secret[BLK_CRYPTO_SW_SECRET_SIZE])
{
	struct qtee_shm in = {}, out = {};
	struct qseecom_scm_desc desc = {};
	int err;
	u32 input_fingerprint = crc32_le(~0U, key, size);
	u32 secret_fingerprint = 0;

	if (size <= BLK_CRYPTO_SW_SECRET_SIZE ||
	    size > BLK_CRYPTO_MAX_HW_WRAPPED_KEY_SIZE)
		return -EINVAL;
	/* Match the legacy ABI's short ephemeral key representation. */
	if (size <= 64) {
		memcpy(secret, key, BLK_CRYPTO_SW_SECRET_SIZE);
		return 0;
	}
	err = qtee_shmbridge_allocate_shm(size, &in);
	if (err)
		return err;
	err = qtee_shmbridge_allocate_shm(BLK_CRYPTO_SW_SECRET_SIZE, &out);
	if (err)
		goto free_in;
	memcpy(in.vaddr, key, size);
	memset(out.vaddr, 0, out.size);
	qtee_shmbridge_flush_shm_buf(&in);
	qtee_shmbridge_flush_shm_buf(&out);
	desc.arginfo = SCM_ARGS(4, SCM_RW, SCM_VAL, SCM_RW, SCM_VAL);
	desc.args[0] = in.paddr;
	desc.args[1] = size;
	desc.args[2] = out.paddr;
	desc.args[3] = BLK_CRYPTO_SW_SECRET_SIZE;
	err = qcom_scm_qseecom_call(SCM_SIP_FNID(SCM_SVC_ES, 7), &desc, false);
	qtee_shmbridge_inv_shm_buf(&out);
	if (!err) {
		memcpy(secret, out.vaddr, BLK_CRYPTO_SW_SECRET_SIZE);
		secret_fingerprint = crc32_le(~0U, secret,
					      BLK_CRYPTO_SW_SECRET_SIZE);
	}
	pr_info("pipa-ice: derive secret size=%zu input_fp=%08x secret_fp=%08x transport=%d secure=%lld\n",
		size, input_fingerprint, secret_fingerprint, err, desc.ret[0]);
	memzero_explicit(out.vaddr, out.size);
	qtee_shmbridge_flush_shm_buf(&out);
	qtee_shmbridge_free_shm(&out);
free_in:
	memzero_explicit(in.vaddr, in.size);
	qtee_shmbridge_flush_shm_buf(&in);
	qtee_shmbridge_free_shm(&in);
	return err;
}
#else
static bool pipa_wrapped_crypto_enabled(void) { return false; }
static int pipa_ice_program_wrapped(struct ufs_hba *hba,
		const struct blk_crypto_key *key, unsigned int slot)
{
	return -EOPNOTSUPP;
}
static int pipa_ice_evict_wrapped(struct ufs_hba *hba, unsigned int slot)
{
	return -EOPNOTSUPP;
}
static int pipa_ice_derive_secret(struct blk_crypto_profile *profile,
		const u8 *key, size_t size,
		u8 secret[BLK_CRYPTO_SW_SECRET_SIZE])
{
	return -EOPNOTSUPP;
}
#endif
#endif
