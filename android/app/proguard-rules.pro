# Room creates its generated database classes (WorkManager's WorkDatabase_Impl among them)
# through the no-argument constructor by reflection; R8 in AGP 9 removed it and the app
# crashed at startup.
-keep class * extends androidx.room.RoomDatabase {
    <init>();
}
