package com.ohmydebug;

import android.net.LinkAddress;
import android.os.IBinder;
import org.json.JSONArray;
import org.json.JSONObject;
import java.lang.reflect.InvocationTargetException;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Fixed operations against the Ethernet service exposed by the running Android firmware. */
public final class EthernetSettings {
    private static final Class<?>[] NONE = new Class<?>[0];

    private static Object get(Object object, String name) throws Exception {
        return object.getClass().getMethod(name, NONE).invoke(object);
    }

    private static InetAddress address(String text) throws Exception {
        String[] parts = text.split("\\.", -1);
        if (parts.length != 4) throw new IllegalArgumentException("Invalid IPv4 address");
        byte[] bytes = new byte[4];
        for (int i = 0; i < 4; i++) {
            int n = Integer.parseInt(parts[i]);
            if (n < 0 || n > 255) throw new IllegalArgumentException("Invalid IPv4 octet");
            bytes[i] = (byte)n;
        }
        return InetAddress.getByAddress(bytes);
    }

    @SuppressWarnings({"rawtypes", "unchecked"})
    private static void run(String[] args) throws Exception {
        boolean write = args.length == 5 && (args[0].equals("static") || args[0].equals("dhcp"));
        if (!write && !(args.length == 2 && args[0].equals("read"))) throw new IllegalArgumentException("Invalid operation");
        String iface = args[1];
        Object binder = Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, "ethernet");
        Class<?> api = Class.forName("android.net.IEthernetManager");
        Object manager = Class.forName("android.net.IEthernetManager$Stub").getMethod("asInterface", IBinder.class).invoke(null, binder);
        if (manager == null || !Arrays.asList((String[])api.getMethod("getAvailableInterfaces").invoke(manager)).contains(iface))
            throw new IllegalStateException("Ethernet service does not manage " + iface);
        Object config = api.getMethod("getConfiguration", String.class).invoke(manager, iface);
        Class<?> ipClass = Class.forName("android.net.IpConfiguration");
        Class<?> staticClass = Class.forName("android.net.StaticIpConfiguration");
        Class<?> assignment = Class.forName("android.net.IpConfiguration$IpAssignment");
        if (write) {
            Object fixed = null;
            if (args[0].equals("static")) {
                String[] cidr = args[2].split("/");
                LinkAddress link = LinkAddress.class.getConstructor(InetAddress.class, int.class)
                    .newInstance(address(cidr[0]), Integer.parseInt(cidr[1]));
                Class<?> factory = Class.forName("android.net.StaticIpConfiguration$Builder");
                Object builder = factory.getConstructor().newInstance();
                factory.getMethod("setIpAddress", LinkAddress.class).invoke(builder, link);
                if (!args[3].isEmpty()) factory.getMethod("setGateway", InetAddress.class).invoke(builder, address(args[3]));
                List<InetAddress> servers = new ArrayList<>();
                if (!args[4].isEmpty()) for (String ip : args[4].split(",")) servers.add(address(ip));
                factory.getMethod("setDnsServers", Iterable.class).invoke(builder, servers);
                Object previous = get(config, "getStaticIpConfiguration");
                if (previous != null) factory.getMethod("setDomains", String.class).invoke(builder, get(previous, "getDomains"));
                fixed = get(builder, "build");
            }
            ipClass.getMethod("setStaticIpConfiguration", staticClass).invoke(config, fixed);
            ipClass.getMethod("setIpAssignment", assignment).invoke(config, Enum.valueOf((Class)assignment,
                args[0].equals("static") ? "STATIC" : "DHCP"));
            api.getMethod("setConfiguration", String.class, ipClass).invoke(manager, iface, config);
            // The native job independently reopens the service to verify the saved profile.
            System.out.println(new JSONObject().put("mode", args[0]));
            return;
        }
        String mode = get(config, "getIpAssignment").toString();
        if (!mode.equals("STATIC") && !mode.equals("DHCP")) throw new IllegalStateException("Unknown Ethernet IP assignment: " + mode);
        JSONObject out = new JSONObject().put("profile", "android-ethernet").put("mode", mode.equals("STATIC") ? "static" : "dhcp");
        Object fixed = get(config, "getStaticIpConfiguration");
        JSONArray servers = new JSONArray();
        if (fixed != null && mode.equals("STATIC")) {
            LinkAddress link = (LinkAddress)get(fixed, "getIpAddress");
            if (link != null) out.put("cidr", link.getAddress().getHostAddress() + "/" + link.getPrefixLength());
            InetAddress gw = (InetAddress)get(fixed, "getGateway");
            if (gw != null) out.put("gateway", gw.getHostAddress());
            for (Object server : (List<?>)get(fixed, "getDnsServers")) servers.put(((InetAddress)server).getHostAddress());
        }
        System.out.println(out.put("dns", servers));
    }

    public static void main(String[] args) {
        try { run(args); }
        catch (Exception failure) {
            Throwable cause = failure instanceof InvocationTargetException ? failure.getCause() : failure;
            System.err.println(cause);
            System.exit(1);
        }
    }
}
