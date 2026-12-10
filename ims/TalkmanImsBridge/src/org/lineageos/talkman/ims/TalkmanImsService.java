// SPDX-License-Identifier: Apache-2.0
package org.lineageos.talkman.ims;

import android.app.PendingIntent;
import android.net.Uri;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.RemoteException;
import android.os.ServiceManager;
import android.os.SystemProperties;
import android.telephony.TelephonyManager;
import android.telephony.ims.ImsCallProfile;
import android.telephony.ims.ImsReasonInfo;
import android.telephony.ims.compat.ImsService;
import android.telephony.ims.compat.feature.MMTelFeature;
import android.telephony.ims.stub.ImsEcbmImplBase;
import android.telephony.ims.stub.ImsMultiEndpointImplBase;
import android.telephony.ims.stub.ImsUtImplBase;
import android.util.Log;

import com.android.ims.ImsConfigListener;
import com.android.ims.ImsServiceClass;
import com.android.ims.internal.IImsCallSession;
import com.android.ims.internal.IImsCallSessionListener;
import com.android.ims.internal.IImsConfig;
import com.android.ims.internal.IImsEcbm;
import com.android.ims.internal.IImsFeatureStatusCallback;
import com.android.ims.internal.IImsMultiEndpoint;
import com.android.ims.internal.IImsRegistrationListener;
import com.android.ims.internal.IImsService;
import com.android.ims.internal.IImsUt;

import java.util.ArrayList;
import java.util.List;

public final class TalkmanImsService extends ImsService {
    private static final String TAG = "TalkmanImsBridge";
    private static final String ENABLE_PROPERTY = "persist.dbg.ims_volte_enable";

    @Override
    public MMTelFeature onCreateMMTelImsFeature(int slotId) {
        // The Oreo binder hard-codes subscription 1 in open and turnOn/OffIms.
        // Leave an unavailable feature for compat, which expects a non-null binder.
        boolean enabled = slotId == 0 && SystemProperties.getInt(ENABLE_PROPERTY, 0) == 1;
        Log.i(TAG, "Legacy MMTEL enabled=" + enabled + " slot=" + slotId);
        return new LegacyMmTel(slotId, enabled);
    }

    @Override
    public MMTelFeature onCreateEmergencyMMTelImsFeature(int slotId) {
        return null;
    }

    private static final class LegacyMmTel extends MMTelFeature {
        private static final long RETRY_MS = 1000;

        private final int mSlotId;
        private final boolean mEnabled;
        private final Handler mHandler = new Handler(Looper.getMainLooper());
        private final Runnable mRefresh = this::refresh;
        private final RegistrationRelay mRegistration = new RegistrationRelay(mHandler);
        private final IImsConfig mConfig = new ConfigRelay(this);
        private IImsService mVendor;
        private IBinder.DeathRecipient mDeathRecipient;
        private boolean mRemoved;
        private boolean mStatusCallbackRegistered;
        private int mNextSessionId;
        private int mSessionId;
        private int mVendorSessionId;
        private PendingIntent mIncomingCall;
        private IImsRegistrationListener mInitialListener;
        private Boolean mEnableRequested;
        private boolean mEnablePending;

        LegacyMmTel(int slotId, boolean enabled) {
            mSlotId = slotId;
            mEnabled = enabled;
        }

        @Override
        public synchronized void onFeatureReady() {
            setFeatureState(mEnabled ? STATE_INITIALIZING : STATE_NOT_AVAILABLE);
        }

        @Override
        public synchronized void addImsFeatureStatusCallback(IImsFeatureStatusCallback callback) {
            super.addImsFeatureStatusCallback(callback);
            if (mEnabled && callback != null && !mRemoved && !mStatusCallbackRegistered) {
                mStatusCallbackRegistered = true;
                // In 12L the local compat controller publishes the container before
                // registering this callback. Let its queued create and initial status
                // callbacks run on the main looper before changing the container to READY.
                mHandler.post(mRefresh);
            }
        }

        private synchronized void refresh() {
            if (mRemoved || !mStatusCallbackRegistered) {
                return;
            }
            try {
                if (mVendor == null) {
                    IBinder binder = ServiceManager.getService("ims");
                    if (binder == null) {
                        retry();
                        return;
                    }
                    IBinder.DeathRecipient death = () -> mHandler.post(() -> binderDied(binder));
                    binder.linkToDeath(death, 0);
                    mVendor = IImsService.Stub.asInterface(binder);
                    mDeathRecipient = death;
                    Log.i(TAG, "Connected to ims for slot " + mSlotId);
                }
                if (mSessionId != 0 && mVendorSessionId == 0) {
                    int id = mVendor.open(mSlotId, ImsServiceClass.MMTEL,
                            mIncomingCall, mRegistration.newVendorListener());
                    if (id <= 0) {
                        mRegistration.reset();
                        Log.w(TAG, "Legacy open returned " + id);
                        setFeatureState(STATE_INITIALIZING);
                        retry();
                        return;
                    }
                    mVendorSessionId = id;
                    Log.i(TAG, "Opened legacy session " + id + " for slot " + mSlotId);
                }
                applyEnableRequest();
                setFeatureState(STATE_READY);
                mHandler.removeCallbacks(mRefresh);
            } catch (RemoteException e) {
                disconnected(e);
            }
        }

        private void retry() {
            mHandler.removeCallbacks(mRefresh);
            mHandler.postDelayed(mRefresh, RETRY_MS);
        }

        private synchronized void binderDied(IBinder binder) {
            if (mVendor != null && mVendor.asBinder() == binder) {
                disconnected(new RemoteException("ims binder died"));
            }
        }

        private void disconnected(RemoteException cause) {
            Log.w(TAG, "Lost legacy IMS for slot " + mSlotId, cause);
            clearVendor();
            mEnablePending = mEnableRequested != null;
            setFeatureState(STATE_NOT_AVAILABLE);
            mRegistration.reset();
            mRegistration.reportDisconnected();
            if (!mRemoved) {
                retry();
            }
        }

        private void clearVendor() {
            if (mVendor != null) {
                mVendor.asBinder().unlinkToDeath(mDeathRecipient, 0);
                mVendor = null;
            }
            mDeathRecipient = null;
            mVendorSessionId = 0;
        }

        @Override
        public synchronized int startSession(PendingIntent incoming, IImsRegistrationListener listener) {
            if (!mEnabled || mRemoved) {
                return 0;
            }
            if (mSessionId == 0 || incoming == null || !incoming.equals(mIncomingCall)) {
                endSession(mSessionId);
                mSessionId = ++mNextSessionId;
                mIncomingCall = incoming;
            } else {
                // The compat adapter uses the same PendingIntent when its listener reattaches.
                removeRegistrationListener(mInitialListener);
            }
            mInitialListener = listener;
            addRegistrationListener(listener);
            // The compat adapter stores this ID once. Re-open a vendor session behind it
            // if the vendor app starts late or its binder dies.
            refresh();
            return mSessionId;
        }

        @Override
        public synchronized void endSession(int sessionId) {
            if (sessionId == 0 || sessionId != mSessionId) {
                return;
            }
            mSessionId = 0;
            mIncomingCall = null;
            removeRegistrationListener(mInitialListener);
            mInitialListener = null;
            mRegistration.reset();
            if (mVendorSessionId > 0) {
                int id = mVendorSessionId;
                mVendorSessionId = 0;
                forward("close", null, vendor -> {
                    vendor.close(id);
                    return null;
                });
            }
        }

        @Override
        public synchronized void onFeatureRemoved() {
            mRemoved = true;
            mHandler.removeCallbacks(mRefresh);
            endSession(mSessionId);
            mRegistration.clear();
            clearVendor();
            setFeatureState(STATE_NOT_AVAILABLE);
        }

        @Override
        public void addRegistrationListener(IImsRegistrationListener listener) {
            mRegistration.add(listener);
        }

        @Override
        public void removeRegistrationListener(IImsRegistrationListener listener) {
            mRegistration.remove(listener);
        }

        private interface VendorCall<T> {
            T run(IImsService service) throws RemoteException;
        }

        private synchronized <T> T forward(String action, T fallback, VendorCall<T> call) {
            if (mVendor != null) {
                try {
                    return call.run(mVendor);
                } catch (RemoteException e) {
                    if (!mVendor.asBinder().isBinderAlive()) {
                        disconnected(e);
                    } else {
                        Log.w(TAG, action + " failed for slot " + mSlotId, e);
                    }
                }
            }
            return fallback;
        }

        private synchronized <T> T forSession(int id, String action, T fallback,
                SessionCall<T> call) {
            if (id == 0 || id != mSessionId || mVendorSessionId == 0) {
                return fallback;
            }
            return forward(action, fallback, vendor -> call.run(vendor, mVendorSessionId));
        }

        private interface SessionCall<T> {
            T run(IImsService service, int vendorId) throws RemoteException;
        }

        @Override
        public synchronized boolean isConnected(int sessionType, int callType) {
            // Oreo's legacy isConnected() returns true unconditionally.
            return mVendorSessionId > 0 && mRegistration.isRegistered();
        }

        @Override
        public synchronized boolean isOpened() {
            return forSession(mSessionId, "isOpened", false, IImsService::isOpened);
        }

        @Override
        public ImsCallProfile createCallProfile(int sessionId, int sessionType, int callType) {
            return forSession(sessionId, "createCallProfile", null,
                    (vendor, id) -> vendor.createCallProfile(id, sessionType, callType));
        }

        @Override
        public IImsCallSession createCallSession(int sessionId, ImsCallProfile profile,
                IImsCallSessionListener listener) {
            return forSession(sessionId, "createCallSession", null,
                    (vendor, id) -> vendor.createCallSession(id, profile, listener));
        }

        @Override
        public IImsCallSession getPendingCallSession(int sessionId, String callId) {
            return forSession(sessionId, "getPendingCallSession", null,
                    (vendor, id) -> vendor.getPendingCallSession(id, callId));
        }

        @Override
        public synchronized ImsUtImplBase getUtInterface() {
            IImsUt ut = forSession(mSessionId, "getUtInterface", null, IImsService::getUtInterface);
            return ut == null ? null : new ImsUtImplBase() {
                @Override
                public IImsUt getInterface() {
                    return ut;
                }
            };
        }

        @Override
        public IImsConfig getConfigInterface() {
            // The controller captures this interface before startSession and retains it.
            return mConfig;
        }

        synchronized IImsConfig requireVendorConfig() throws RemoteException {
            IImsConfig config = forward("getConfigInterface", null,
                    vendor -> vendor.getConfigInterface(mSlotId));
            if (config == null) {
                throw new RemoteException("Legacy IMS config unavailable for slot " + mSlotId);
            }
            return config;
        }

        @Override
        public synchronized void turnOnIms() {
            requestEnable(true);
        }

        @Override
        public synchronized void turnOffIms() {
            requestEnable(false);
        }

        private void requestEnable(boolean enabled) {
            if (!mEnabled || mRemoved) {
                return;
            }
            mEnableRequested = enabled;
            mEnablePending = true;
            if (mStatusCallbackRegistered) {
                mHandler.removeCallbacks(mRefresh);
                mHandler.post(mRefresh);
            }
        }

        private void applyEnableRequest() throws RemoteException {
            if (mEnablePending) {
                if (mEnableRequested) {
                    mVendor.turnOnIms(mSlotId);
                } else {
                    mVendor.turnOffIms(mSlotId);
                }
                mEnablePending = false;
            }
        }

        @Override
        public synchronized ImsEcbmImplBase getEcbmInterface() {
            IImsEcbm ecbm = forSession(mSessionId, "getEcbmInterface", null,
                    IImsService::getEcbmInterface);
            return ecbm == null ? null : new ImsEcbmImplBase() {
                @Override
                public IImsEcbm getImsEcbm() {
                    return ecbm;
                }
            };
        }

        @Override
        public synchronized void setUiTTYMode(int mode, Message onComplete) {
            forSession(mSessionId, "setUiTTYMode", null, (vendor, id) -> {
                vendor.setUiTTYMode(id, mode, onComplete);
                return null;
            });
        }

        @Override
        public synchronized ImsMultiEndpointImplBase getMultiEndpointInterface() {
            IImsMultiEndpoint multiEndpoint = forSession(mSessionId, "getMultiEndpointInterface",
                    null, IImsService::getMultiEndpointInterface);
            return multiEndpoint == null ? null : new ImsMultiEndpointImplBase() {
                @Override
                public IImsMultiEndpoint getIImsMultiEndpoint() {
                    return multiEndpoint;
                }
            };
        }
    }

    // IImsService only supports replacing the session's listener, with no remove operation.
    // The relay is the sole listener passed to open and the vendor removes it on close.
    private static final class RegistrationRelay {
        private final Handler mHandler;
        // These fields are accessed on mHandler, which also orders callbacks and subscriptions.
        private final List<IImsRegistrationListener> mListeners = new ArrayList<>();
        private Event mRegistrationState;
        private Event mCapabilities;
        private volatile VendorListener mVendorListener;
        private volatile boolean mRegistered;

        RegistrationRelay(Handler handler) {
            mHandler = handler;
        }

        void add(IImsRegistrationListener listener) {
            if (listener != null) {
                mHandler.post(() -> {
                    if (mListeners.stream().noneMatch(
                            current -> current.asBinder().equals(listener.asBinder()))) {
                        mListeners.add(listener);
                        send(mRegistrationState, listener);
                        send(mCapabilities, listener);
                    }
                });
            }
        }

        void remove(IImsRegistrationListener listener) {
            if (listener != null) {
                mHandler.post(() -> mListeners.removeIf(
                        current -> current.asBinder().equals(listener.asBinder())));
            }
        }

        IImsRegistrationListener newVendorListener() {
            VendorListener listener = new VendorListener();
            mVendorListener = listener;
            return listener;
        }

        boolean isRegistered() {
            return mRegistered;
        }

        void reportDisconnected() {
            mHandler.post(() -> {
                if (mVendorListener == null) {
                    Event event = listener -> listener.registrationDisconnected(new ImsReasonInfo());
                    mRegistrationState = event;
                    mListeners.forEach(listener -> send(event, listener));
                }
            });
        }

        void reset() {
            mVendorListener = null;
            mRegistered = false;
            mHandler.post(() -> {
                mRegistered = false;
                mRegistrationState = null;
                mCapabilities = null;
            });
        }

        void clear() {
            mHandler.post(mListeners::clear);
            reset();
        }

        private interface Event {
            void send(IImsRegistrationListener listener) throws RemoteException;
        }

        private void send(Event event, IImsRegistrationListener listener) {
            if (event != null) {
                try {
                    event.send(listener);
                } catch (RemoteException e) {
                    Log.w(TAG, "Registration callback failed", e);
                }
            }
        }

        private final class VendorListener extends IImsRegistrationListener.Stub {
            private void postIfCurrent(Runnable action) {
                mHandler.post(() -> {
                    if (mVendorListener == this) {
                        action.run();
                    }
                });
            }

            private void dispatch(Event event) {
                postIfCurrent(() -> mListeners.forEach(listener -> send(event, listener)));
            }

            private void dispatchRegistration(boolean registered, Event event) {
                // Cache genuine callbacks for listeners added after open returns.
                postIfCurrent(() -> {
                    mRegistered = registered;
                    mRegistrationState = event;
                    mListeners.forEach(listener -> send(event, listener));
                });
            }

            @Override public void registrationConnected() {
                dispatchRegistration(true, IImsRegistrationListener::registrationConnected);
            }

            @Override public void registrationProgressing() {
                dispatchRegistration(false, IImsRegistrationListener::registrationProgressing);
            }

            @Override public void registrationConnectedWithRadioTech(int tech) {
                dispatchRegistration(true,
                        listener -> listener.registrationConnectedWithRadioTech(tech));
            }

            @Override public void registrationProgressingWithRadioTech(int tech) {
                dispatchRegistration(false,
                        listener -> listener.registrationProgressingWithRadioTech(tech));
            }

            @Override public void registrationDisconnected(ImsReasonInfo reason) {
                dispatchRegistration(false, listener -> listener.registrationDisconnected(reason));
            }

            @Override public void registrationResumed() {
                dispatch(IImsRegistrationListener::registrationResumed);
            }

            @Override public void registrationSuspended() {
                dispatch(IImsRegistrationListener::registrationSuspended);
            }

            @Override public void registrationServiceCapabilityChanged(int serviceClass, int event) {
                dispatch(listener -> listener.registrationServiceCapabilityChanged(serviceClass, event));
            }

            @Override public void registrationFeatureCapabilityChanged(int serviceClass, int[] enabled,
                    int[] disabled) {
                int[] enabledSnapshot = enabled == null ? null : enabled.clone();
                int[] disabledSnapshot = disabled == null ? null : disabled.clone();
                postIfCurrent(() -> {
                    mCapabilities = listener -> listener.registrationFeatureCapabilityChanged(
                            serviceClass, enabledSnapshot, disabledSnapshot);
                    mListeners.forEach(listener -> send(mCapabilities, listener));
                });
            }

            @Override public void voiceMessageCountUpdate(int count) {
                dispatch(listener -> listener.voiceMessageCountUpdate(count));
            }

            @Override public void registrationAssociatedUriChanged(Uri[] uris) {
                dispatch(listener -> listener.registrationAssociatedUriChanged(uris));
            }

            @Override public void registrationChangeFailed(int tech, ImsReasonInfo reason) {
                dispatch(listener -> listener.registrationChangeFailed(tech, reason));
            }
        }
    }

    private static final class ConfigRelay extends IImsConfig.Stub {
        private final LegacyMmTel mFeature;

        ConfigRelay(LegacyMmTel feature) {
            mFeature = feature;
        }

        @Override public int getProvisionedValue(int item) throws RemoteException {
            return mFeature.requireVendorConfig().getProvisionedValue(item);
        }

        @Override public String getProvisionedStringValue(int item) throws RemoteException {
            return mFeature.requireVendorConfig().getProvisionedStringValue(item);
        }

        @Override public int setProvisionedValue(int item, int value) throws RemoteException {
            return mFeature.requireVendorConfig().setProvisionedValue(item, value);
        }

        @Override public int setProvisionedStringValue(int item, String value)
                throws RemoteException {
            return mFeature.requireVendorConfig().setProvisionedStringValue(item, value);
        }

        @Override public void getFeatureValue(int feature, int network, ImsConfigListener listener)
                throws RemoteException {
            mFeature.requireVendorConfig().getFeatureValue(feature, network, listener);
        }

        @Override public void setFeatureValue(int feature, int network, int value,
                ImsConfigListener listener) throws RemoteException {
            // Oreo maps unknown feature IDs to voice, which can overwrite the VoLTE setting
            // when 12L sends UT, call composer or NR requests.
            boolean lte = network == TelephonyManager.NETWORK_TYPE_LTE
                    && (feature == 0 || feature == 1);
            boolean iwlan = network == TelephonyManager.NETWORK_TYPE_IWLAN
                    && (feature == 2 || feature == 3);
            if (lte || iwlan) {
                mFeature.requireVendorConfig().setFeatureValue(feature, network, value, listener);
            } else if (listener != null) {
                listener.onSetFeatureResponse(feature, network, -1 /* unknown */, 1 /* failed */);
            }
        }

        @Override public boolean getVolteProvisioned() throws RemoteException {
            return mFeature.requireVendorConfig().getVolteProvisioned();
        }

        @Override public void getVideoQuality(ImsConfigListener listener) throws RemoteException {
            mFeature.requireVendorConfig().getVideoQuality(listener);
        }

        @Override public void setVideoQuality(int quality, ImsConfigListener listener)
                throws RemoteException {
            mFeature.requireVendorConfig().setVideoQuality(quality, listener);
        }
    }
}
