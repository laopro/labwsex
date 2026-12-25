/* Prender y apagar el Bluetooth como GNOME y KDE: apagado queda con la radio bloqueada (rfkill). BlueZ no puede encenderlo solo y
 * systemd-rfkill lo recuerda al reiniciar y al hibernar. Solo se bloquea el adaptador (hci*): bloquear tambien el interruptor de la
 * laptop lo desconecta, y pareceria que no hay Bluetooth. */
#define BT_ON "rfkill unblock bluetooth; bluetoothctl power on"
#define BT_OFF "bluetoothctl power off; rfkill block $(rfkill -rno ID,DEVICE | sed -n 's/ hci.*//p')"
