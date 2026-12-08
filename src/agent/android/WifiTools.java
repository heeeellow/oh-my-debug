package com.ohmydebug;

import android.net.wifi.ScanResult;
import android.net.wifi.SupplicantState;
import android.net.wifi.WifiConfiguration;
import android.net.wifi.WifiInfo;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.os.ResultReceiver;
import java.io.BufferedReader;
import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.net.Inet4Address;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import org.json.JSONArray;
import org.json.JSONObject;

/** All operations target the primary station under the Agent's existing system identity. */
public final class WifiTools {
  private static final String PACKAGE = "com.android.shell";
  private final Class<?> api = Class.forName("android.net.wifi.IWifiManager");
  private final IBinder binder;
  private final Object manager;
  private WifiTools() throws Exception {
    binder = (IBinder) Class.forName("android.os.ServiceManager")
                 .getMethod("getService", String.class)
                 .invoke(null, "wifi");
    if (binder == null)
      throw new IllegalStateException("WLAN 服务不可用");
    manager = Class.forName("android.net.wifi.IWifiManager$Stub")
                  .getMethod("asInterface", IBinder.class)
                  .invoke(null, binder);
  }
  private Object attributed(String name) throws Exception {
    try {
      return api.getMethod(name, String.class, String.class).invoke(manager, PACKAGE, null);
    } catch (NoSuchMethodException old) {
      try {
        return api.getMethod(name, String.class).invoke(manager, PACKAGE);
      } catch (NoSuchMethodException legacy) {
        return api.getMethod(name).invoke(manager);
      }
    }
  }
  private static String iface() throws Exception {
    return (String) Class.forName("android.os.SystemProperties")
        .getMethod("get", String.class, String.class)
        .invoke(null, "wifi.interface", "wlan0");
  }
  private static String security(String flags) {
    if (flags.contains("EAP") || flags.contains("WEP") || flags.contains("OWE")
        || flags.contains("WAPI") || flags.contains("DPP"))
      return "unsupported";
    if (flags.contains("PSK") && (flags.contains("RSN") || flags.contains("WPA2")))
      return "wpa2";
    if (flags.contains("SAE"))
      return "wpa3";
    return flags.contains("WPA") || flags.contains("RSN") ? "unsupported" : "open";
  }
  private JSONObject status(String name) throws Exception {
    boolean on = ((Integer) api.getMethod("getWifiEnabledState").invoke(manager)) == 3;
    JSONObject result = new JSONObject()
                            .put("schema", "wlan.status/v1")
                            .put("interface", name)
                            .put("interfaces", new JSONArray().put(name))
                            .put("radio", on)
                            .put("associated", false);
    JSONArray ips = new JSONArray(), aps = new JSONArray();
    NetworkInterface device = NetworkInterface.getByName(name);
    if (device != null)
      for (InterfaceAddress addr : device.getInterfaceAddresses())
        if (addr.getAddress() instanceof Inet4Address)
          ips.put(addr.getAddress().getHostAddress() + "/" + addr.getNetworkPrefixLength());
    long latest = 0;
    if (on) {
      WifiInfo info = (WifiInfo) attributed("getConnectionInfo");
      if (info != null && info.getSupplicantState() == SupplicantState.COMPLETED) {
        String ssid = info.getSSID();
        if (ssid != null && ssid.length() >= 2 && ssid.startsWith("\"") && ssid.endsWith("\""))
          ssid = ssid.substring(1, ssid.length() - 1);
        result.put("associated", true).put("ssid", ssid).put("bssid", info.getBSSID());
      }
      try {
        for (Object obj : (List<?>) attributed("getScanResults")) {
          ScanResult r = (ScanResult) obj;
          latest = Math.max(latest, r.timestamp);
          if (aps.length() >= 192 || r.SSID == null || r.SSID.isEmpty() || r.BSSID == null)
            continue;
          aps.put(new JSONObject()
                  .put("ssid", r.SSID)
                  .put("bssid", r.BSSID.toLowerCase(Locale.ROOT))
                  .put("frequency", r.frequency + " MHz")
                  .put("signal", r.level + " dBm")
                  .put("security", security(r.capabilities))
                  .put("security_label", r.capabilities));
        }
      } catch (InvocationTargetException denied) {
        result.put("scan_error", "系统未提供可读的热点列表");
      }
    }
    return result.put("ipv4", ips).put("aps", aps).put("latest_scan_us", latest);
  }
  private void connect(JSONObject input) throws Exception {
    String ssid = input.getString("ssid"), type = input.getString("security"),
           key = input.optString("credential", "");
    if (Build.VERSION.SDK_INT < 30) {
      WifiConfiguration cfg = new WifiConfiguration();
      cfg.SSID = "\"" + ssid + "\"";
      cfg.BSSID = input.getString("bssid");
      int auth = type.equals("open") ? WifiConfiguration.KeyMgmt.NONE
          : type.equals("wpa3")      ? WifiConfiguration.KeyMgmt.class.getField("SAE").getInt(null)
                                     : WifiConfiguration.KeyMgmt.WPA_PSK;
      cfg.allowedKeyManagement.set(auth);
      if (!type.equals("open"))
        cfg.preSharedKey = key.matches("[0-9a-fA-F]{64}") ? key : "\"" + key + "\"";
      int network;
      try {
        network =
            (Integer) api.getMethod("addOrUpdateNetwork", WifiConfiguration.class, String.class)
                .invoke(manager, cfg, PACKAGE);
      } catch (NoSuchMethodException old) {
        network = (Integer) api.getMethod("addOrUpdateNetwork", WifiConfiguration.class)
                      .invoke(manager, cfg);
      }
      if (network < 0)
        throw new IllegalStateException("系统拒绝保存热点");
      Object ok;
      try {
        ok = api.getMethod("enableNetwork", int.class, boolean.class, String.class)
                 .invoke(manager, network, true, PACKAGE);
      } catch (NoSuchMethodException old) {
        ok =
            api.getMethod("enableNetwork", int.class, boolean.class).invoke(manager, network, true);
      }
      if (Boolean.FALSE.equals(ok))
        throw new IllegalStateException("系统拒绝连接热点");
      return;
    }
    // Fixed Wi-Fi service operation. The passphrase only crosses stdin and Binder, never a process
    // argument.
    List<String> args = new ArrayList<>();
    args.add("connect-network");
    args.add(ssid);
    args.add(type);
    if (!type.equals("open"))
      args.add(key);
    args.add("-b");
    args.add(input.getString("bssid"));
    final CountDownLatch done = new CountDownLatch(1);
    final int[] code = {-1};
    ResultReceiver receiver = new ResultReceiver(null) {
      protected void onReceiveResult(int status, Bundle data) {
        code[0] = status;
        done.countDown();
      }
    };
    Method call = IBinder.class.getMethod("shellCommand", FileDescriptor.class,
        FileDescriptor.class, FileDescriptor.class, String[].class,
        Class.forName("android.os.ShellCallback"), ResultReceiver.class);
    try (FileOutputStream sink = new FileOutputStream("/dev/null");
        FileInputStream empty = new FileInputStream("/dev/null")) {
      call.invoke(binder, empty.getFD(), sink.getFD(), sink.getFD(), args.toArray(new String[0]),
          null, receiver);
      if (!done.await(6, TimeUnit.SECONDS) || code[0] != 0)
        throw new IllegalStateException("固件拒绝连接请求");
    }
  }
  private JSONObject run(String action, JSONObject input) throws Exception {
    String name = iface(), wanted = input.optString("interface", "");
    if (!wanted.isEmpty() && !name.equals(wanted))
      throw new IllegalArgumentException("无线接口已变化");
    if (action.equals("status"))
      return status(name);
    Object accepted = Boolean.TRUE;
    if (action.equals("radio"))
      accepted = api.getMethod("setWifiEnabled", String.class, boolean.class)
                     .invoke(manager, PACKAGE, input.getBoolean("enabled"));
    else if (action.equals("scan"))
      accepted = attributed("startScan");
    else if (action.equals("disconnect")) {
      try {
        accepted = api.getMethod("disconnect", String.class).invoke(manager, PACKAGE);
      } catch (NoSuchMethodException old) {
        accepted = api.getMethod("disconnect").invoke(manager);
      }
    } else if (action.equals("connect"))
      connect(input);
    else
      throw new IllegalArgumentException("未知操作");
    if (Boolean.FALSE.equals(accepted))
      throw new IllegalStateException("系统拒绝请求");
    return new JSONObject().put("accepted", true);
  }
  public static void main(String[] args) throws Exception {
    JSONObject response;
    try {
      String line = new BufferedReader(new InputStreamReader(System.in, "UTF-8")).readLine();
      response = new WifiTools().run(args[0], new JSONObject(line));
    } catch (Exception failure) {
      Throwable cause = failure instanceof InvocationTargetException ? failure.getCause() : failure;
      // Vendor messages may contain input values. Only return the exception class.
      response = new JSONObject().put(
          "error", "WLAN 服务操作失败（权限或固件接口）· " + cause.getClass().getSimpleName());
    }
    System.out.println(response.toString());
  }
}
